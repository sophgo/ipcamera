#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/error.h>
#include <libavutil/mem.h>
#include <libavutil/opt.h>

#include "aov_record.h"
#include "aov_mp4_timing.h"

#define AOV_LOG_TAG "AOV_RECORD"
#include "aov_log.h"

#define PARAMETER_SET_BYTES 2048
#define IO_BUFFER_BYTES (32 * 1024)
#define FRAGMENT_MAX_BYTES (1024 * 1024)
#define LOW_BATCH_MAX_BYTES (8u * 1024u * 1024u)

static AOV_CONFIG_S g_cfg;
static FILE *g_index;
static int g_dir_fd = -1;
static int g_video_fd = -1;
static AVFormatContext *g_mux;
static AVIOContext *g_io;
static uint8_t *g_scratch;
static uint8_t g_sps[PARAMETER_SET_BYTES], g_pps[PARAMETER_SET_BYTES];
static size_t g_sps_len, g_pps_len;
static int g_failed, g_rotate, g_parameters_changed;
static aov_record_mode_e g_mode;
static char g_session[PATH_MAX], g_partial[PATH_MAX], g_final[PATH_MAX];
static char g_filename[64], g_reason[32] = "startup";
static uint64_t g_segment, g_frames, g_first_boot_ns;
static uint64_t g_last_venc_pts, g_high_elapsed_us, g_last_sync_ns, g_event;
static uint64_t g_last_stamp_boot_ns, g_last_stamp_wall_ns;
static uint32_t g_last_sequence;
static int g_fragment_closed, g_pts_fallback_logged;
static size_t g_fragment_bytes;
static uint32_t g_fragment_samples;
static int64_t g_tail_duration_offset = -1;
static int64_t g_last_pts = -1;

/* Only encoded bytes and capture stamps survive STR, never SDK buffers. */
typedef struct low_frame_s {
    struct low_frame_s *next;
    aov_record_stamp_s stamp;
    size_t length;
    uint8_t data[];
} low_frame_s;

static low_frame_s *g_low_head, *g_low_tail;
static unsigned int g_low_count;
static size_t g_low_bytes;
static int drain_low_batch(void);
static int write_data_now(const uint8_t *data, size_t length,
                          const aov_record_stamp_s *stamp);

unsigned int aov_record_pending_frames(void)
{
    return g_low_count;
}

static const char *mode_name(void)
{
    return g_mode == AOV_RECORD_LOW ? "aov" : "normal";
}

static int fail(const char *operation, int error)
{
    char message[AV_ERROR_MAX_STRING_SIZE];
    if (error < 0) av_strerror(error, message, sizeof(message));
    else snprintf(message, sizeof(message), "%s", strerror(error));
    AOV_ERR("%s: %s", operation, message);
    g_failed = 1;
    return -1;
}

static int clock_ns(clockid_t clock, uint64_t *value)
{
    struct timespec ts;
    if (clock_gettime(clock, &ts) != 0 || ts.tv_sec < 0) return -1;
    *value = (uint64_t)ts.tv_sec * UINT64_C(1000000000) + ts.tv_nsec;
    return 0;
}

int aov_record_get_stamp(VENC_STREAM_S *stream, aov_record_stamp_s *stamp)
{
    if (!stream || !stream->pstPack || !stream->u32PackCount || !stamp) return -EINVAL;
    if (clock_ns(CLOCK_BOOTTIME, &stamp->boottime_ns) != 0 ||
        clock_ns(CLOCK_REALTIME, &stamp->realtime_ns) != 0) {
        int error = errno ? errno : EINVAL;
        AOV_ERR("stream timestamp seq=%u: %s", stream->u32Seq, strerror(error));
        return -error;
    }
    stamp->venc_pts = stream->pstPack[0].u64PTS;
    /* Parameter-set packs may have no PTS; preserve the picture pack's PTS. */
    for (uint32_t i = 1; !stamp->venc_pts && i < stream->u32PackCount; ++i)
        stamp->venc_pts = stream->pstPack[i].u64PTS;
    stamp->sequence = stream->u32Seq;
    return 0;
}

int aov_record_pts_before(uint64_t venc_pts, uint64_t cutoff_us)
{
    if (!venc_pts) return 0; /* Some parameter packs do not carry a PTS. */
    if (venc_pts <= UINT32_MAX) {
        uint32_t delta = (uint32_t)venc_pts - (uint32_t)cutoff_us;
        return delta > INT32_MAX;
    }
    return venc_pts < cutoff_us;
}

int aov_record_stream_size(const VENC_STREAM_S *stream, size_t *length)
{
    if (!stream || !length || (stream->u32PackCount && !stream->pstPack)) return -EINVAL;
    *length = 0;
    size_t used = 0;
    for (uint32_t i = 0; i < stream->u32PackCount; ++i) {
        const VENC_PACK_S *pack = &stream->pstPack[i];
        if (pack->u32Offset > pack->u32Len) {
            AOV_ERR("invalid pack seq=%u pack=%u/%u len=%u offset=%u",
                    stream->u32Seq, i, stream->u32PackCount, pack->u32Len, pack->u32Offset);
            return -EINVAL;
        }
        size_t bytes = pack->u32Len - pack->u32Offset;
        if (!bytes) continue;
        if (!pack->pu8Addr || bytes > SIZE_MAX - used) {
            AOV_ERR("invalid pack seq=%u pack=%u/%u len=%u offset=%u mapped=%d",
                    stream->u32Seq, i, stream->u32PackCount, pack->u32Len,
                    pack->u32Offset, !!pack->pu8Addr);
            return -EINVAL;
        }
        used += bytes;
    }
    *length = used;
    return 0;
}

int aov_record_copy_stream(const VENC_STREAM_S *stream, uint8_t *data,
                           size_t capacity, size_t *length)
{
    int ret = aov_record_stream_size(stream, length);
    if (ret != 0) return ret;
    if (*length > capacity) {
        AOV_ERR("stream exceeds buffer seq=%u packs=%u bytes=%zu capacity=%zu",
                stream->u32Seq, stream->u32PackCount, *length, capacity);
        return -ENOBUFS;
    }
    if (*length && !data) return -EINVAL;
    size_t used = 0;
    for (uint32_t i = 0; i < stream->u32PackCount; ++i) {
        const VENC_PACK_S *pack = &stream->pstPack[i];
        size_t bytes = pack->u32Len - pack->u32Offset;
        if (!bytes) continue;
        memcpy(data + used, pack->pu8Addr + pack->u32Offset, bytes);
        used += bytes;
    }
    return 0;
}

static int start_code(const uint8_t *data, size_t length, size_t from,
                      size_t *offset, size_t *prefix)
{
    for (size_t i = from; i + 3 <= length; ++i) {
        if (data[i] || data[i + 1]) continue;
        if (data[i + 2] == 1) {
            *offset = i;
            *prefix = 3;
            return 1;
        }
        if (i + 4 <= length && !data[i + 2] && data[i + 3] == 1) {
            *offset = i;
            *prefix = 4;
            return 1;
        }
    }
    return 0;
}

int aov_record_is_idr(const uint8_t *data, size_t length)
{
    size_t at, prefix, from = 0;
    if (!data) return 0;
    while (start_code(data, length, from, &at, &prefix)) {
        from = at + prefix;
        if (from < length && (data[from] & 31) == 5) return 1;
    }
    return 0;
}

static int cache_parameters(const uint8_t *data, size_t length, int *has_picture)
{
    size_t at, prefix, from = 0;
    *has_picture = 0;
    int found = 0;
    while (start_code(data, length, from, &at, &prefix)) {
        size_t begin = at + prefix, next, next_prefix;
        if (begin >= length || (data[begin] & 128)) return -1;
        size_t end = start_code(data, length, begin, &next, &next_prefix) ? next : length;
        while (end > begin && data[end - 1] == 0) --end;
        int type = data[begin] & 31;
        if (type >= 1 && type <= 5) *has_picture = 1;
        if (type == 7 || type == 8) {
            size_t bytes = end - begin;
            uint8_t *target = type == 7 ? g_sps : g_pps;
            size_t *old_length = type == 7 ? &g_sps_len : &g_pps_len;
            if (bytes < (type == 7 ? 4u : 2u) || bytes > PARAMETER_SET_BYTES) return -1;
            if (*old_length && (*old_length != bytes || memcmp(target, data + begin, bytes))) {
                /* Finish frames encoded with the old parameter sets before
                 * changing the cache used to open their MP4 segment. */
                if (g_low_head && aov_record_flush() != 0) return -1;
                g_rotate = 1;
                g_parameters_changed = 1;
            }
            memcpy(target, data + begin, bytes);
            *old_length = bytes;
        }
        found = 1;
        from = begin;
    }
    return found ? 0 : -1;
}

int aov_record_prime_stream(const VENC_STREAM_S *stream)
{
    size_t length;
    if (!g_scratch || aov_record_copy_stream(stream, g_scratch,
            AOV_RECORD_MAX_FRAME_BYTES, &length) != 0) return -1;
    if (!length) return 0;
    return aov_record_prime_data(g_scratch, length);
}

int aov_record_prime_data(const uint8_t *data, size_t length)
{
    int has_picture;
    if (!data || !length || length > AOV_RECORD_MAX_FRAME_BYTES) return -1;
    return cache_parameters(data, length, &has_picture);
}

static int io_write(void *opaque, uint8_t *data, int size)
{
    int fd = *(int *)opaque;
    int used = 0;
    while (used < size) {
        ssize_t written = write(fd, data + used, size - used);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) return AVERROR(written < 0 ? errno : EIO);
        used += written;
    }
    return size;
}

static int64_t io_seek(void *opaque, int64_t offset, int whence)
{
    int fd = *(int *)opaque;
    if (whence == AVSEEK_SIZE) {
        struct stat st;
        return fstat(fd, &st) == 0 ? st.st_size : AVERROR(errno);
    }
    off_t result = lseek(fd, offset, whence & ~AVSEEK_FORCE);
    return result >= 0 ? (int64_t)result : AVERROR(errno);
}

static void free_mux(void)
{
    if (g_mux) avformat_free_context(g_mux);
    g_mux = NULL;
    g_fragment_closed = 0;
    g_fragment_bytes = 0;
    g_fragment_samples = 0;
    g_tail_duration_offset = -1;
    if (g_io) {
        av_freep(&g_io->buffer);
        avio_context_free(&g_io);
    }
    if (g_video_fd >= 0) close(g_video_fd);
    g_video_fd = -1;
}

static int flush_fragment(void)
{
    if (!g_fragment_samples) return 0;
    int64_t begin = avio_tell(g_io);
    int ret = av_write_frame(g_mux, NULL);
    if (ret < 0) return fail("fragment flush", ret);
    avio_flush(g_io);
    if (g_io->error < 0) return fail("video flush", g_io->error);
    if (aov_mp4_tail_duration(g_video_fd, begin, avio_tell(g_io),
            g_fragment_samples, &g_tail_duration_offset) != 0)
        return fail("locate fragment sample duration", EINVAL);
    /* Publish a complete playable frame before STR. Its unknown final hold
     * time uses the configured cadence; the next frame corrects it in place.
     * Keep movenc's internal tail at 1 tick, so subnominal next PTS never
     * trips its pre-frag_discont overlap check. */
    uint32_t nominal = g_mode == AOV_RECORD_LOW && !g_cfg.record_time_lapse ?
                       g_cfg.wakeup_interval_ms : 1000 / g_cfg.high_fps;
    if (aov_mp4_set_duration(g_video_fd, g_tail_duration_offset, nominal ? nominal : 1) != 0)
        return fail("publish fragment duration", errno ? errno : EIO);
    g_fragment_closed = 1;
    g_fragment_bytes = 0;
    g_fragment_samples = 0;
    return 0;
}

static int sync_record(void)
{
    if (!g_index || g_failed) return -1;
    if (g_io) {
        /* avio_flush alone cannot flush the muxer's in-memory fragment. */
        if (flush_fragment() != 0) return -1;
    }
    if (g_video_fd >= 0 && fdatasync(g_video_fd) != 0) return fail("video sync", errno);
    if (fflush(g_index) != 0 || ferror(g_index)) return fail("index flush", errno ? errno : EIO);
    if (fdatasync(fileno(g_index)) != 0 || fsync(g_dir_fd) != 0)
        return fail("index/directory sync", errno);
    if (clock_ns(CLOCK_BOOTTIME, &g_last_sync_ns) != 0) return fail("sync timestamp", errno);
    return 0;
}

static int finish_segment(void)
{
    if (!g_mux) return g_failed ? -1 : 0;
    if (flush_fragment() != 0) return -1;
    int ret = av_write_trailer(g_mux);
    avio_flush(g_io);
    if (ret >= 0 && g_io->error < 0) ret = g_io->error;
    if (ret >= 0 && fdatasync(g_video_fd) != 0) ret = AVERROR(errno);
    if (close(g_video_fd) != 0 && ret >= 0) ret = AVERROR(errno);
    g_video_fd = -1;
    free_mux();
    if (ret < 0) return fail("close segment (partial retained)", ret);
    if (rename(g_partial, g_final) != 0) return fail("publish segment", errno);
    if (fprintf(g_index, "{\"type\":\"close\",\"segment\":%" PRIu64
            ",\"file\":\"%s\",\"frames\":%" PRIu64 "}\n",
            g_segment, g_filename, g_frames) < 0) return fail("close index", errno);
    AOV_LOG("closed %s (%" PRIu64 " frames)", g_filename, g_frames);
    return sync_record();
}

static int open_segment(const aov_record_stamp_s *stamp)
{
    ++g_segment;
    g_frames = 0;
    g_first_boot_ns = stamp->boottime_ns;
    g_last_venc_pts = stamp->venc_pts;
    g_last_stamp_boot_ns = stamp->boottime_ns;
    g_last_stamp_wall_ns = stamp->realtime_ns;
    g_last_sequence = stamp->sequence;
    g_high_elapsed_us = 0;
    g_fragment_closed = g_pts_fallback_logged = 0;
    g_fragment_bytes = 0;
    g_fragment_samples = 0;
    g_tail_duration_offset = -1;
    g_last_pts = -1;
    g_rotate = 0;
    g_parameters_changed = 0;
    char fps[24];
    if (g_mode == AOV_RECORD_NORMAL)
        snprintf(fps, sizeof(fps), "%d", g_cfg.high_fps);
    else if (1000 % g_cfg.wakeup_interval_ms == 0)
        snprintf(fps, sizeof(fps), "%d", 1000 / g_cfg.wakeup_interval_ms);
    else {
        snprintf(fps, sizeof(fps), "%.6f", 1000.0 / g_cfg.wakeup_interval_ms);
        char *end = fps + strlen(fps) - 1;
        while (*end == '0') *end-- = '\0';
    }
    snprintf(g_filename, sizeof(g_filename), "%06" PRIu64 "_%sfps.mp4", g_segment, fps);
    int n = snprintf(g_final, sizeof(g_final), "%s/%s", g_session, g_filename);
    if (n < 0 || (size_t)n >= sizeof(g_final)) return fail("segment path", ENAMETOOLONG);
    n = snprintf(g_partial, sizeof(g_partial), "%s.part", g_final);
    if (n < 0 || (size_t)n >= sizeof(g_partial)) return fail("partial path", ENAMETOOLONG);
    g_video_fd = open(g_partial, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (g_video_fd < 0) return fail("create segment", errno);
    int ret = avformat_alloc_output_context2(&g_mux, NULL, "mp4", g_partial);
    if (ret < 0 || !g_mux) goto error;
    uint8_t *buffer = av_malloc(IO_BUFFER_BYTES);
    if (!buffer) { ret = AVERROR(ENOMEM); goto error; }
    g_io = avio_alloc_context(buffer, IO_BUFFER_BYTES, 1, &g_video_fd, NULL, io_write, io_seek);
    if (!g_io) { av_free(buffer); ret = AVERROR(ENOMEM); goto error; }
    g_mux->pb = g_io;
    g_mux->flags |= AVFMT_FLAG_CUSTOM_IO;
    AVStream *video = avformat_new_stream(g_mux, NULL);
    if (!video) { ret = AVERROR(ENOMEM); goto error; }
    video->time_base = (AVRational){1, 1000};
    video->codecpar->codec_type = AVMEDIA_TYPE_VIDEO;
    video->codecpar->codec_id = AV_CODEC_ID_H264;
    video->codecpar->width = g_cfg.main_width;
    video->codecpar->height = g_cfg.main_height;
    size_t extra_len = 8 + g_sps_len + g_pps_len;
    video->codecpar->extradata = av_mallocz(extra_len + AV_INPUT_BUFFER_PADDING_SIZE);
    if (!video->codecpar->extradata) { ret = AVERROR(ENOMEM); goto error; }
    video->codecpar->extradata_size = extra_len;
    uint8_t *extra = video->codecpar->extradata;
    memcpy(extra, "\0\0\0\1", 4);
    memcpy(extra + 4, g_sps, g_sps_len);
    memcpy(extra + 4 + g_sps_len, "\0\0\0\1", 4);
    memcpy(extra + 8 + g_sps_len, g_pps, g_pps_len);
    AVDictionary *options = NULL;
    av_dict_set(&options, "movflags", "frag_custom+empty_moov+default_base_moof", 0);
    av_dict_set(&options, "video_track_timescale", "1000", 0);
    ret = avformat_write_header(g_mux, &options);
    av_dict_free(&options);
    if (ret < 0) goto error;
    if (fprintf(g_index, "{\"type\":\"open\",\"segment\":%" PRIu64
            ",\"file\":\"%s\",\"mode\":\"%s\",\"reason\":\"%s\",\"event\":%" PRIu64
            ",\"start_boot_ms\":%" PRIu64 ",\"start_wall_ms\":%" PRIu64
            ",\"playback\":\"%s\"}\n", g_segment, g_filename, mode_name(), g_reason, g_event,
            stamp->boottime_ns / UINT64_C(1000000), stamp->realtime_ns / UINT64_C(1000000),
            g_mode == AOV_RECORD_LOW && g_cfg.record_time_lapse ? "time_lapse" : "real_time") < 0)
        return fail("open index", errno);
    AOV_LOG("opened %s/%s.part", g_session, g_filename);
    return 0;
error:
    free_mux();
    return fail("open MP4", ret < 0 ? ret : AVERROR(ENOMEM));
}

int aov_record_set_mode(aov_record_mode_e mode, const char *reason)
{
    if (!g_index || g_failed || !reason || strlen(reason) >= sizeof(g_reason)) return -1;
    if (mode != AOV_RECORD_LOW && mode != AOV_RECORD_NORMAL) return -1;
    for (const char *p = reason; *p; ++p)
        if (!((*p >= 'a' && *p <= 'z') || *p == '_' || (*p >= '0' && *p <= '9'))) return -1;
    if (mode == g_mode && strcmp(reason, g_reason) == 0) return 0;
    if (g_low_head && aov_record_flush() != 0) return -1;
    if (finish_segment() != 0) return -1;
    g_mode = mode;
    snprintf(g_reason, sizeof(g_reason), "%s", reason);
    if (mode == AOV_RECORD_NORMAL && strcmp(reason, "startup") && strcmp(reason, "debug")) ++g_event;
    g_rotate = 0;
    return 0;
}

static int64_t frame_pts(const aov_record_stamp_s *stamp)
{
    int64_t elapsed_ms = (stamp->boottime_ns >= g_first_boot_ns) ?
        (int64_t)((stamp->boottime_ns - g_first_boot_ns) / UINT64_C(1000000)) : 0;
    int64_t pts = elapsed_ms;
    if (g_mode == AOV_RECORD_LOW && g_cfg.record_time_lapse)
        pts = (int64_t)(g_frames * 1000 / g_cfg.high_fps);
    else if (g_mode == AOV_RECORD_NORMAL) {
        if (g_frames) {
            uint64_t delta_us = UINT64_MAX;
            if (stamp->venc_pts <= UINT32_MAX && g_last_venc_pts <= UINT32_MAX)
                delta_us = (uint32_t)stamp->venc_pts - (uint32_t)g_last_venc_pts;
            else if (stamp->venc_pts >= g_last_venc_pts)
                delta_us = stamp->venc_pts - g_last_venc_pts;
            /* Unwrap incremental media PTS, without switching absolute clock
             * origins when delivery falls behind. A reset/clock correction
             * uses sequence spacing for this interval only. */
            uint64_t boot_us = stamp->boottime_ns >= g_last_stamp_boot_ns ?
                (stamp->boottime_ns - g_last_stamp_boot_ns) / 1000 : 0;
            uint64_t wall_us = stamp->realtime_ns >= g_last_stamp_wall_ns ?
                (stamp->realtime_ns - g_last_stamp_wall_ns) / 1000 : UINT64_MAX;
            uint64_t skew_us = wall_us >= boot_us ? wall_us - boot_us : boot_us - wall_us;
            /* A genuine long capture gap can exceed 2s. Accept it when
             * monotonic delivery time supports it; reject resets/wall-clock
             * steps rather than treating every long gap as a clock reset. */
            if (!stamp->venc_pts || !g_last_venc_pts || !delta_us ||
                delta_us > INT32_MAX || skew_us > 1000000 ||
                (delta_us > 2000000 && delta_us > boot_us + 2000000)) {
                uint64_t invalid_delta = delta_us;
                uint32_t frames = stamp->sequence - g_last_sequence;
                if (!frames || frames > (uint32_t)g_cfg.high_fps * 10) frames = 1;
                delta_us = (uint64_t)frames * 1000000 / g_cfg.high_fps;
                if (!g_pts_fallback_logged) {
                    AOV_WARN("invalid/reset VENC PTS: prev=%" PRIu64
                             " now=%" PRIu64 " delta_us=%" PRIu64
                             " delivery_us=%" PRIu64 " seq=%u->%u; using sequence spacing",
                             g_last_venc_pts, stamp->venc_pts, invalid_delta, boot_us,
                             g_last_sequence, stamp->sequence);
                    g_pts_fallback_logged = 1;
                }
            }
            g_high_elapsed_us += delta_us;
        }
        pts = g_high_elapsed_us / 1000;
    }
    g_last_venc_pts = stamp->venc_pts;
    g_last_sequence = stamp->sequence;
    g_last_stamp_boot_ns = stamp->boottime_ns;
    g_last_stamp_wall_ns = stamp->realtime_ns;
    return pts > g_last_pts ? pts : g_last_pts + 1;
}

static int write_data_now(const uint8_t *data, size_t length,
                          const aov_record_stamp_s *stamp)
{
    if (!g_index || g_failed || !data || !stamp || !length ||
        length > AOV_RECORD_MAX_FRAME_BYTES) return -1;
    int picture;
    if (cache_parameters(data, length, &picture) != 0) return fail("invalid Annex B frame", EINVAL);
    if (!picture) return AOV_RECORD_WAIT_IDR;
    int key = aov_record_is_idr(data, length);
    if (g_mux && g_parameters_changed && !key) {
        if (finish_segment() != 0) return -1;
        return AOV_RECORD_WAIT_IDR;
    }
    if (g_mux && g_rotate && key && finish_segment() != 0) return -1;
    if (!g_mux) {
        if (!key || !g_sps_len || !g_pps_len) return AOV_RECORD_WAIT_IDR;
        if (open_segment(stamp) != 0) return -1;
    }
    AVPacket packet;
    av_init_packet(&packet);
    packet.data = NULL;
    packet.size = 0;
    int ret = av_new_packet(&packet, (int)length);
    if (ret < 0) return fail("allocate video packet", ret);
    memcpy(packet.data, data, length);
    int64_t pts = frame_pts(stamp);
    packet.pts = packet.dts = pts;
    /* Avoid a multi-sample fragment whose shared default duration is 1ms:
     * its tail must have an independently editable duration field. */
    if (g_fragment_samples && pts - g_last_pts == 1 && flush_fragment() != 0) {
        av_packet_unref(&packet); return -1;
    }
    if (g_fragment_closed && g_tail_duration_offset >= 0 &&
        (pts - g_last_pts > INT_MAX || aov_mp4_set_duration(g_video_fd,
            g_tail_duration_offset, pts - g_last_pts) != 0)) {
        av_packet_unref(&packet); return fail("correct previous sample duration", EINVAL);
    }
    /* Disk duration is corrected independently of movenc's overlap check. */
    packet.duration = 1;
    packet.stream_index = 0;
    if (key) packet.flags |= AV_PKT_FLAG_KEY;
    if (g_fragment_closed) {
        /* Without frag_discont movenc replaces the first DTS of a fragment
         * with the previous fragment's end, collapsing LOW sleep intervals. */
        ret = av_opt_set(g_mux->priv_data, "movflags", "+frag_discont", 0);
        if (ret < 0) { av_packet_unref(&packet); return fail("fragment timestamp", ret); }
    }
    ret = av_write_frame(g_mux, &packet);
    av_packet_unref(&packet);
    g_fragment_closed = 0;
    if (ret < 0 || g_io->error < 0) return fail("write video fragment", ret < 0 ? ret : g_io->error);
    g_fragment_bytes += length;
    ++g_fragment_samples;
    /* Bound muxer memory even if rate control or the sync interval is wrong.
     * This emits a fragment; durable video/index sync keeps its own cadence. */
    ++g_frames;
    g_last_pts = pts;
    if (g_fragment_bytes >= FRAGMENT_MAX_BYTES && flush_fragment() != 0) return -1;
    if (fprintf(g_index, "{\"type\":\"frame\",\"segment\":%" PRIu64
            ",\"number\":%" PRIu64 ",\"seq\":%" PRIu32 ",\"pts_ms\":%" PRId64
            ",\"boot_ms\":%" PRIu64 ",\"wall_ms\":%" PRIu64 ",\"venc_pts\":%" PRIu64
            ",\"key\":%s}\n", g_segment, g_frames, stamp->sequence, pts,
            stamp->boottime_ns / UINT64_C(1000000), stamp->realtime_ns / UINT64_C(1000000),
            stamp->venc_pts, key ? "true" : "false") < 0) return fail("frame index", errno);
    if (g_mode == AOV_RECORD_NORMAL) {
        uint64_t write_boot_ns;
        if (clock_ns(CLOCK_BOOTTIME, &write_boot_ns) != 0) return fail("write timestamp", errno);
        if (write_boot_ns >= g_last_sync_ns &&
            write_boot_ns - g_last_sync_ns >= (uint64_t)g_cfg.record_sync_ms * UINT64_C(1000000) &&
            aov_record_flush() != 0) return -1;
    }
    int64_t bytes = avio_tell(g_io);
    if ((g_cfg.record_segment_seconds > 0 && stamp->boottime_ns >= g_first_boot_ns &&
         stamp->boottime_ns - g_first_boot_ns >= (uint64_t)g_cfg.record_segment_seconds * UINT64_C(1000000000)) ||
        (bytes >= 0 && (uint64_t)bytes + g_fragment_bytes >=
         (uint64_t)g_cfg.record_segment_mb * 1024 * 1024))
        g_rotate = 1;
    return g_rotate ? AOV_RECORD_REQUEST_IDR : 0;
}

static int drain_low_batch(void)
{
    while (g_low_head) {
        low_frame_s *frame = g_low_head;
        g_low_head = frame->next;
        --g_low_count;
        g_low_bytes -= sizeof(*frame) + frame->length;
        int ret = write_data_now(frame->data, frame->length, &frame->stamp);
        free(frame);
        if (ret < 0) return -1;
        if (ret == AOV_RECORD_WAIT_IDR) return fail("buffered frame lost IDR context", EINVAL);
    }
    g_low_tail = NULL;
    return 0;
}

int aov_record_flush(void)
{
    if (!g_index || g_failed) return -1;
    unsigned int count = g_low_count;
    size_t bytes = g_low_bytes;
    if (drain_low_batch() != 0 || sync_record() != 0) return -1;
    if (count) AOV_LOG("LOW batch synced: %u frames, %zu buffered bytes", count, bytes);
    return 0;
}

int aov_record_write_data(const uint8_t *data, size_t length,
                          const aov_record_stamp_s *stamp)
{
    if (g_mode != AOV_RECORD_LOW) return write_data_now(data, length, stamp);
    if (!g_index || g_failed || !data || !stamp || !length ||
        length > AOV_RECORD_MAX_FRAME_BYTES) return -1;
    int picture;
    if (cache_parameters(data, length, &picture) != 0) return fail("invalid Annex B frame", EINVAL);
    if (!picture) return AOV_RECORD_WAIT_IDR;
    int key = aov_record_is_idr(data, length);
    if (g_parameters_changed && !key && !g_low_head) {
        if (finish_segment() != 0) return -1;
        return AOV_RECORD_WAIT_IDR;
    }
    if (!g_mux && !g_low_head && (!key || !g_sps_len || !g_pps_len))
        return AOV_RECORD_WAIT_IDR;
    size_t bytes = sizeof(low_frame_s) + length;
    if (g_low_bytes + bytes > LOW_BATCH_MAX_BYTES && aov_record_flush() != 0) return -1;
    low_frame_s *frame = malloc(bytes);
    if (!frame) return fail("allocate LOW frame buffer", ENOMEM);
    frame->next = NULL;
    frame->stamp = *stamp;
    frame->length = length;
    memcpy(frame->data, data, length);
    if (g_low_tail) g_low_tail->next = frame;
    else g_low_head = frame;
    g_low_tail = frame;
    ++g_low_count;
    g_low_bytes += bytes;
    if (g_low_count >= (unsigned int)g_cfg.record_low_batch_frames) {
        if (aov_record_flush() != 0) return -1;
    }
    return g_rotate ? AOV_RECORD_REQUEST_IDR : 0;
}

int aov_record_write_frame(VENC_STREAM_S *stream)
{
    size_t length;
    aov_record_stamp_s stamp;
    if (!g_scratch || aov_record_get_stamp(stream, &stamp) != 0 ||
        aov_record_copy_stream(stream, g_scratch, AOV_RECORD_MAX_FRAME_BYTES, &length) != 0)
        return fail("invalid encoder stream", EINVAL);
    if (!length) return AOV_RECORD_WAIT_IDR;
    return aov_record_write_data(g_scratch, length, &stamp);
}

static int sync_parent_directory(const char *path)
{
    char parent[PATH_MAX];
    snprintf(parent, sizeof(parent), "%s", path);
    char *slash = strrchr(parent, '/');
    if (!slash) snprintf(parent, sizeof(parent), ".");
    else if (slash == parent) parent[1] = '\0';
    else *slash = '\0';
    int fd = open(parent, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return -1;
    int ret = fsync(fd);
    int saved_errno = errno;
    close(fd);
    errno = saved_errno;
    return ret;
}

static int make_directory(const char *path)
{
    char copy[PATH_MAX];
    if (!path || !*path || strlen(path) >= sizeof(copy)) return -1;
    snprintf(copy, sizeof(copy), "%s", path);
    size_t length = strlen(copy);
    while (length > 1 && copy[length - 1] == '/') copy[--length] = '\0';
    for (char *p = copy + 1; ; ++p) {
        if (*p != '/' && *p != '\0') continue;
        char saved = *p;
        *p = '\0';
        int ret = mkdir(copy, 0755);
        if (ret != 0 && errno != EEXIST) return -1;
        struct stat st;
        if (stat(copy, &st) != 0 || !S_ISDIR(st.st_mode)) return -1;
        if (ret == 0 && sync_parent_directory(copy) != 0) return -1;
        *p = saved;
        if (!saved) break;
    }
    return 0;
}

int aov_record_init(const AOV_CONFIG_S *cfg)
{
    if (!cfg || g_index || g_scratch || cfg->high_fps <= 0 || cfg->high_fps > 120 ||
        cfg->wakeup_interval_ms <= 0 || cfg->record_segment_seconds < 0 ||
        cfg->record_segment_mb <= 0 || cfg->record_sync_ms <= 0 || cfg->record_low_batch_frames <= 0 ||
        cfg->main_width <= 0 || cfg->main_height <= 0 || make_directory(cfg->record_path) != 0)
        return -1;
    g_cfg = *cfg;
    g_failed = g_rotate = g_parameters_changed = 0;
    g_mode = AOV_RECORD_NORMAL;
    snprintf(g_reason, sizeof(g_reason), "startup");
    g_segment = g_frames = g_event = 0;
    g_sps_len = g_pps_len = 0;
    uint64_t now;
    if (clock_ns(CLOCK_BOOTTIME, &now) != 0) return -1;
    /* mkdir is the uniqueness reservation; system-time rollback cannot overwrite
     * another recording session, even after restarting this process. */
    int reserved = 0;
    for (unsigned int attempt = 0; attempt < 1024; ++attempt) {
        int n = snprintf(g_session, sizeof(g_session), "%s/session_%ld_%" PRIu64 "_%u",
                         cfg->record_path, (long)getpid(), now, attempt);
        if (n < 0 || (size_t)n >= sizeof(g_session)) return -1;
        if (mkdir(g_session, 0755) == 0) { reserved = 1; break; }
        if (errno != EEXIST) return -1;
    }
    if (!reserved) return -1;
    int parent_fd = open(cfg->record_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (parent_fd < 0) return -1;
    int sync_ret = fsync(parent_fd);
    close(parent_fd);
    if (sync_ret != 0) return -1;
    g_dir_fd = open(g_session, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (g_dir_fd < 0) return -1;
    char index_path[PATH_MAX];
    int n = snprintf(index_path, sizeof(index_path), "%s/index.jsonl", g_session);
    if (n < 0 || (size_t)n >= sizeof(index_path)) goto error;
    int index_fd = open(index_path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (index_fd < 0) goto error;
    g_index = fdopen(index_fd, "w");
    if (!g_index) { close(index_fd); goto error; }
    g_scratch = malloc(AOV_RECORD_MAX_FRAME_BYTES);
    if (!g_scratch) goto error;
    if (fprintf(g_index, "{\"type\":\"session\",\"version\":1,\"format\":\"fragmented_mp4\","
            "\"timestamp\":\"GetStream_completion\",\"width\":%d,\"height\":%d,\"high_fps\":%d,"
            "\"wakeup_ms\":%d,\"low_batch_frames\":%d,\"sample_timing\":\"next_pts_nominal_tail\"}\n",
            cfg->main_width, cfg->main_height, cfg->high_fps,
            cfg->wakeup_interval_ms, cfg->record_low_batch_frames) < 0 || aov_record_flush() != 0) goto error;
    AOV_LOG("session=%s, MP4 segments=%ds/%dMiB (0s=size only), LOW RAM batch=%d frames/8MiB, playback=%s",
            g_session, cfg->record_segment_seconds, cfg->record_segment_mb, cfg->record_low_batch_frames,
            cfg->record_time_lapse ? "time_lapse" : "real_time");
    return 0;
error:
    aov_record_close();
    return -1;
}

int aov_record_close(void)
{
    if (g_index && !g_failed && g_low_head) aov_record_flush();
    if (g_mux && !g_failed) finish_segment();
    while (g_low_head) {
        low_frame_s *frame = g_low_head;
        g_low_head = frame->next;
        free(frame);
    }
    g_low_tail = NULL;
    g_low_count = 0;
    g_low_bytes = 0;
    free_mux();
    if (g_index) {
        if (!g_failed && aov_record_flush() != 0) AOV_ERR("final index sync failed");
        if (fclose(g_index) != 0) fail("index close", errno);
    }
    g_index = NULL;
    if (g_dir_fd >= 0) close(g_dir_fd);
    g_dir_fd = -1;
    free(g_scratch);
    g_scratch = NULL;
    return g_failed ? -1 : 0;
}
