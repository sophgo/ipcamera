/* Count real Linux descriptors across mux rotation, mode switches and errors. */
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <libavformat/avformat.h>
#include "aov_record.h"

static int fail_video_write, injected_errors;

ssize_t __real_write(int fd, const void *data, size_t length);
ssize_t __wrap_write(int fd, const void *data, size_t length)
{
    if (fail_video_write) {
        char link[64], path[4096];
        snprintf(link, sizeof(link), "/proc/self/fd/%d", fd);
        ssize_t n = readlink(link, path, sizeof(path) - 1);
        assert(n >= 0);
        path[n] = '\0';
        if (strstr(path, ".mp4.part")) {
            fail_video_write = 0;
            ++injected_errors;
            errno = ENOSPC;
            return -1;
        }
    }
    return __real_write(fd, data, length);
}

static int fd_count(void)
{
    DIR *dir = opendir("/proc/self/fd");
    assert(dir);
    int count = 0;
    struct dirent *entry;
    while ((entry = readdir(dir)))
        if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..")) ++count;
    assert(!closedir(dir));
    return count - 1; /* Exclude the temporary counting descriptor. */
}

static void advance(aov_record_stamp_s *stamp)
{
    stamp->boottime_ns += UINT64_C(5000000000);
    stamp->realtime_ns += UINT64_C(5000000000);
    stamp->venc_pts += UINT64_C(5000000);
    ++stamp->sequence;
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    AVFormatContext *input = NULL;
    AVPacket *idr = av_packet_alloc();
    assert(idr);
    assert(!avformat_open_input(&input, argv[1], NULL, NULL));
    assert(avformat_find_stream_info(input, NULL) >= 0);
    assert(!av_read_frame(input, idr));
    avformat_close_input(&input);
    assert(aov_record_is_idr(idr->data, idr->size));
    const int baseline = fd_count();

    AOV_CONFIG_S cfg = aov_config_get_default();
    cfg.main_width = 320;
    cfg.main_height = 180;
    cfg.record_path = argv[2];
    cfg.record_segment_seconds = 1;
    cfg.record_low_batch_frames = 1; /* Exercise immediate errors and real fd lifecycle. */
    aov_record_stamp_s stamp = {0};
    VENC_PACK_S pack = {0};
    VENC_STREAM_S stream = {.pstPack = &pack, .u32PackCount = 1};
    assert(!aov_record_get_stamp(&stream, &stamp));

    for (int session = 0; session < 20; ++session) {
        assert(!aov_record_init(&cfg));
        assert(fd_count() == baseline + 2); /* Directory and index. */
        for (int segment = 0; segment < 50; ++segment) {
            if (!(session % 2)) {
                aov_record_mode_e mode = segment % 2 ? AOV_RECORD_NORMAL : AOV_RECORD_LOW;
                assert(!aov_record_set_mode(mode, mode == AOV_RECORD_LOW ? "no_target" : "button"));
                assert(fd_count() == baseline + 2); /* Old MP4 already closed. */
            } else if (!segment) {
                assert(!aov_record_set_mode(AOV_RECORD_LOW, "no_target"));
            }
            assert(aov_record_write_data(idr->data, idr->size, &stamp) == 0);
            assert(fd_count() == baseline + 3); /* Only one current MP4. */
            assert(!aov_record_flush());
            advance(&stamp);
            if (session % 2) {
                /* Expire the duration limit; the next IDR rotates the file. */
                assert(aov_record_write_data(idr->data, idr->size, &stamp) == AOV_RECORD_REQUEST_IDR);
                assert(!aov_record_flush());
                assert(fd_count() == baseline + 3);
                advance(&stamp);
            }
        }
        assert(!aov_record_close());
        assert(fd_count() == baseline);
        assert(!aov_record_close()); /* Repeated shutdown must remain safe. */
        assert(fd_count() == baseline);
    }

    /* Model card exhaustion during an active fragment; shutdown still closes
     * the partial MP4, index and directory, and the next session can start. */
    cfg.record_segment_seconds = 60;
    cfg.record_low_batch_frames = 30;
    assert(!aov_record_init(&cfg));
    assert(!aov_record_set_mode(AOV_RECORD_LOW, "no_target"));
    assert(!aov_record_write_data(idr->data, idr->size, &stamp));
    assert(!aov_record_flush());
    advance(&stamp);
    assert(!aov_record_write_data(idr->data, idr->size, &stamp));
    fail_video_write = 1;
    assert(aov_record_flush() == -1 && injected_errors == 1);
    assert(aov_record_close() == -1);
    assert(fd_count() == baseline);
    assert(!aov_record_init(&cfg));
    assert(!aov_record_close());
    assert(fd_count() == baseline);

    av_packet_free(&idr);
    printf("1000 MP4 segments across 20 sessions (mode switches and duration rotation), "
           "ENOSPC cleanup and reinit: fd baseline=%d, recording=%d, shutdown=%d PASS\n",
           baseline, baseline + 3, fd_count());
    return 0;
}
