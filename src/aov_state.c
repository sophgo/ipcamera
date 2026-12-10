#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <time.h>
#include <errno.h>
#include <stdatomic.h>

#include "aov_state.h"
#include "aov_config.h"
#include "aov_platform.h"
#include "aov_pipeline.h"
#include "aov_detect.h"
#include "aov_record.h"
#include "aov_rtsp.h"
#include "aov_osd.h"

#define AOV_LOG_TAG "AOV_STATE"
#include "aov_log.h"

/* Bounded memory; frames beyond this limit are reported, never truncated. */
#define STREAM_QUEUE_DEPTH 60

typedef struct {
    uint8_t *data; /* Owned buffer, sized to this frame, bounded by 2MiB. */
    size_t size;
    aov_record_stamp_s stamp;
} aov_queued_frame_s;

/* ============================================================ */
/* 状态机上下文 */
/* ============================================================ */

typedef struct {
    /* 配置 */
    const AOV_CONFIG_S *cfg;

    /* 状态 */
    _Atomic aov_state_e state;
    _Atomic int         running;

    /* 检测结果（detect 线程每轮更新） */
    _Atomic int person_count;
    _Atomic int detection_valid;
    _Atomic unsigned int no_target_frames;

    /* 无目标计时（高帧率模式用） */
    unsigned long no_target_start_ms;
    int button_hold_active; /* Startup warmup must also honor a button event. */

    /* 线程 */
    pthread_t tid_get_frame;
    pthread_t tid_consume;
    pthread_t tid_detect;
    pthread_t tid_switch;
    unsigned int threads_started;

    /* FIFO preserves H.264 reference order. On overflow resume at an IDR. */
    pthread_mutex_t stream_lock;
    pthread_cond_t stream_cond;
    aov_queued_frame_s stream_queue[STREAM_QUEUE_DEPTH];
    unsigned int stream_head, stream_count;
    int stream_wait_idr;
    uint32_t last_venc_sequence;
    uint64_t min_venc_pts;
    int mode_initialized;
    int low_continuous; /* Entry/recovery captures run awake until a valid IDR. */

    /* HIGH FPS 的业务线程在 LOW FPS 阶段停在用户态等待处。 */
    pthread_mutex_t work_lock;
    pthread_cond_t  work_cond;
    int             workers_paused;
    unsigned int    active_workers; /* bit0=取流，bit1=消费，bit2=检测 */

} aov_state_ctx_t;

static aov_state_ctx_t g_ctx;

/* Caller holds stream_lock, or all producers/consumers are paused/joined. */
static void clear_stream_queue(aov_state_ctx_t *ctx)
{
    while (ctx->stream_count) {
        aov_queued_frame_s *frame = &ctx->stream_queue[ctx->stream_head];
        free(frame->data);
        memset(frame, 0, sizeof(*frame));
        ctx->stream_head = (ctx->stream_head + 1) % STREAM_QUEUE_DEPTH;
        --ctx->stream_count;
    }
    ctx->stream_head = 0;
}

static void detection_update(aov_state_ctx_t *ctx, int ret, int persons)
{
    ctx->person_count = persons;
    if (ret != 0 || persons > 0) {
        ctx->no_target_frames = 0;
    } else if (ctx->cfg->startup_no_target_frames > 0 &&
               ctx->no_target_frames < (unsigned int)ctx->cfg->startup_no_target_frames) {
        ++ctx->no_target_frames;
    }
    ctx->detection_valid = (ret == 0);
}

static void detection_overlay(int ret, const aov_detect_result_s *result)
{
    int osd_ret = ret == 0 ? aov_osd_update_detection(result) : aov_osd_clear_detection();
    if (osd_ret != 0) AOV_ERR("detection overlay update failed");
}

/* State thread owns the clock text; detection workers only update boxes. */
static void recording_clock_overlay(void)
{
    if (aov_osd_update_time() != 0) AOV_ERR("recording datetime update failed");
}

static long long elapsed_ms(const struct timespec *start, const struct timespec *end)
{
    return (long long)(end->tv_sec - start->tv_sec) * 1000
         + (end->tv_nsec - start->tv_nsec) / 1000000;
}

static void mark_time(struct timespec *ts)
{
    if (clock_gettime(CLOCK_BOOTTIME, ts) != 0)
        memset(ts, 0, sizeof(*ts));
}

static int worker_begin(aov_state_ctx_t *ctx, unsigned int bit)
{
    pthread_mutex_lock(&ctx->work_lock);
    while (ctx->running && ctx->workers_paused)
        pthread_cond_wait(&ctx->work_cond, &ctx->work_lock);
    int running = ctx->running;
    if (running) ctx->active_workers |= bit;
    pthread_mutex_unlock(&ctx->work_lock);
    return running;
}

static void worker_end(aov_state_ctx_t *ctx, unsigned int bit)
{
    pthread_mutex_lock(&ctx->work_lock);
    ctx->active_workers &= ~bit;
    pthread_cond_broadcast(&ctx->work_cond);
    pthread_mutex_unlock(&ctx->work_lock);
}

static void workers_pause(aov_state_ctx_t *ctx)
{
    pthread_mutex_lock(&ctx->work_lock);
    ctx->workers_paused = 1;
    while (ctx->running && ctx->active_workers) {
        struct timespec until;
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_sec += 3;
        if (pthread_cond_timedwait(&ctx->work_cond, &ctx->work_lock, &until) == ETIMEDOUT)
            AOV_LOG("waiting for workers: busy_mask=0x%x (1=VENC, 2=write/RTSP, 4=AI)",
                    ctx->active_workers);
    }
    pthread_mutex_unlock(&ctx->work_lock);
}

static void workers_resume(aov_state_ctx_t *ctx)
{
    pthread_mutex_lock(&ctx->work_lock);
    ctx->workers_paused = 0;
    pthread_cond_broadcast(&ctx->work_cond);
    pthread_mutex_unlock(&ctx->work_lock);
}

/* ============================================================ */
/* 工具函数 */
/* ============================================================ */

static unsigned long get_time_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

/* ============================================================ */
/* Thread 1: get_frame_thread
 * 持续排空 VENC 码流（关键：不等待下游处理，否则 es fifo 满 →
 * VENC 停止消费输入帧 → VB 块滞留 → VPSS 饿死）
 * ============================================================ */

static int record_queued_frame(aov_state_ctx_t *ctx, const aov_queued_frame_s *frame, int send_rtsp)
{
    (void)send_rtsp; /* RTSP is currently compiled out. */
    int ret = aov_record_write_data(frame->data, frame->size, &frame->stamp);
    if (ret < 0) {
        AOV_ERR("recording failed; stopping before STR");
        ctx->running = 0;
        return -1;
    }
    if (ret > 0 && ctx->running && aov_pipeline_request_idr() != 0) {
        AOV_ERR("cannot request recording IDR; stopping");
        ctx->running = 0;
        return -1;
    }
#if AOV_ENABLE_RTSP
    if (send_rtsp && ret != AOV_RECORD_WAIT_IDR && aov_rtsp_is_running()) {
        VENC_PACK_S pack = {0};
        VENC_STREAM_S stream = {0};
        pack.pu8Addr = (uint8_t *)frame->data;
        pack.u32Len = frame->size;
        pack.u64PTS = frame->stamp.venc_pts;
        pack.bFrameEnd = CVI_TRUE;
        stream.pstPack = &pack;
        stream.u32PackCount = 1;
        stream.u32Seq = frame->stamp.sequence;
        aov_rtsp_send_frame(&stream);
    }
#endif
    return 0;
}

static void *get_frame_thread(void *arg)
{
    aov_state_ctx_t *ctx = arg;
    unsigned int observed = 0;
    unsigned int empty = 0;
    uint64_t stats_bytes = 0;
    size_t stats_peak = 0;
    pthread_setname_np(pthread_self(), "aov_venc");
    AOV_LOG("get_frame_thread started");
    while (ctx->running) {
        if (!worker_begin(ctx, 1)) break;
        VENC_STREAM_S stream = {0};
        if (aov_pipeline_get_venc_stream(&stream, 3000) != 0) {
            worker_end(ctx, 1);
            if (ctx->running) usleep(10000);
            continue;
        }
        aov_queued_frame_s frame = {0};
        int size_ret = aov_record_stream_size(&stream, &frame.size);
        uint32_t sequence = stream.u32Seq, packs = stream.u32PackCount;
        int stamp_ret = 0, copy_ret = 0;
        if (size_ret == 0 && frame.size) {
            stamp_ret = aov_record_get_stamp(&stream, &frame.stamp);
            if (frame.size > AOV_RECORD_MAX_FRAME_BYTES) {
                copy_ret = -EMSGSIZE;
            } else if (stamp_ret == 0) {
                frame.data = malloc(frame.size);
                copy_ret = frame.data ? aov_record_copy_stream(&stream, frame.data,
                                        frame.size, &frame.size) : -ENOMEM;
            }
        }
        int release_ret = aov_pipeline_release_venc_stream(&stream);
        if (size_ret != 0 || stamp_ret != 0 || copy_ret != 0 || release_ret != 0) {
            AOV_ERR("VENC frame failed seq=%u packs=%u bytes=%zu limit=%u "
                    "size_ret=%d stamp_ret=%d copy_ret=%d release_ret=%d; stopping",
                    sequence, packs, frame.size, AOV_RECORD_MAX_FRAME_BYTES,
                    size_ret, stamp_ret, copy_ret, release_ret);
            free(frame.data);
            ctx->running = 0;
            worker_end(ctx, 1);
            break;
        }
        if (!frame.size) {
            if (++empty <= 3 || empty % 64 == 0)
                AOV_LOG("skipping empty VENC result seq=%u packs=%u count=%u", sequence, packs, empty);
            worker_end(ctx, 1);
            continue;
        }
        if (++observed <= 3)
            AOV_LOG("VENC stream seq=%u packs=%u bytes=%zu pts=%llu",
                    sequence, packs, frame.size, (unsigned long long)frame.stamp.venc_pts);
        stats_bytes += frame.size;
        if (frame.size > stats_peak) stats_peak = frame.size;
        if (observed % 60 == 0) {
            AOV_DBG("VENC 60-frame payload: mean=%llu bytes peak=%zu bytes (target=%dkbps)",
                    (unsigned long long)(stats_bytes / 60), stats_peak, ctx->cfg->bitrate_kbps);
            stats_bytes = stats_peak = 0;
        }
        int key = aov_record_is_idr(frame.data, frame.size);
        /* Until the boundary's first IDR is queued, the consumer is idle.
         * Preserve separate SPS/PPS packets as well as a discarded old IDR. */
        if (ctx->min_venc_pts && aov_record_prime_data(frame.data, frame.size) != 0) {
            free(frame.data);
            ctx->running = 0;
            worker_end(ctx, 1);
            break;
        }
        if (ctx->min_venc_pts &&
            aov_record_pts_before(frame.stamp.venc_pts, ctx->min_venc_pts)) {
            if (key && aov_pipeline_request_idr() != 0) ctx->running = 0;
            AOV_LOG("discarded pre-boundary VENC frame seq=%u; requesting fresh IDR=%d",
                    frame.stamp.sequence, key);
            free(frame.data);
            worker_end(ctx, 1);
            continue;
        }
        if (key && ctx->min_venc_pts) {
            AOV_LOG("fresh recording IDR accepted: seq=%u", frame.stamp.sequence);
            ctx->min_venc_pts = 0;
        }
        int request_idr = 0;
        pthread_mutex_lock(&ctx->stream_lock);
        int sequence_gap = ctx->last_venc_sequence && frame.stamp.sequence &&
                           frame.stamp.sequence != (uint32_t)(ctx->last_venc_sequence + 1);
        ctx->last_venc_sequence = frame.stamp.sequence;
        if (ctx->stream_count == STREAM_QUEUE_DEPTH || sequence_gap) {
            AOV_ERR("record queue overflow/sequence gap: queued=%u seq=%u; recovering at IDR",
                    ctx->stream_count, frame.stamp.sequence);
            clear_stream_queue(ctx);
            ctx->stream_wait_idr = 1;
            request_idr = !key;
        }
        if (key) ctx->stream_wait_idr = 0;
        if (!ctx->stream_wait_idr) {
            unsigned int tail = (ctx->stream_head + ctx->stream_count) % STREAM_QUEUE_DEPTH;
            ctx->stream_queue[tail] = frame;
            frame.data = NULL; /* Ownership transfers to FIFO. */
            ++ctx->stream_count;
            pthread_cond_signal(&ctx->stream_cond);
        }
        pthread_mutex_unlock(&ctx->stream_lock);
        free(frame.data);
        if (request_idr && aov_pipeline_request_idr() != 0) ctx->running = 0;
        worker_end(ctx, 1);
    }
    AOV_LOG("get_frame_thread exited");
    return NULL;
}

static void *stream_consume_thread(void *arg)
{
    aov_state_ctx_t *ctx = arg;
    pthread_setname_np(pthread_self(), "aov_stream");
    AOV_LOG("stream_consume_thread started");
    while (ctx->running) {
        pthread_mutex_lock(&ctx->stream_lock);
        while (ctx->running && !ctx->stream_count)
            pthread_cond_wait(&ctx->stream_cond, &ctx->stream_lock);
        pthread_mutex_unlock(&ctx->stream_lock);
        if (!worker_begin(ctx, 2)) break;
        pthread_mutex_lock(&ctx->stream_lock);
        if (!ctx->stream_count) {
            pthread_mutex_unlock(&ctx->stream_lock);
            worker_end(ctx, 2);
            continue;
        }
        aov_queued_frame_s frame = ctx->stream_queue[ctx->stream_head];
        memset(&ctx->stream_queue[ctx->stream_head], 0, sizeof(frame));
        ctx->stream_head = (ctx->stream_head + 1) % STREAM_QUEUE_DEPTH;
        --ctx->stream_count;
        pthread_mutex_unlock(&ctx->stream_lock);
        record_queued_frame(ctx, &frame, 1);
        free(frame.data);
        worker_end(ctx, 2);
    }
    AOV_LOG("stream_consume_thread exited");
    return NULL;
}

/* Only the state thread calls this, after all stream workers have paused. */
static int drain_record_queue(aov_state_ctx_t *ctx)
{
    while (ctx->stream_count) {
        aov_queued_frame_s *frame = &ctx->stream_queue[ctx->stream_head];
        int ret = record_queued_frame(ctx, frame, 0);
        free(frame->data);
        memset(frame, 0, sizeof(*frame));
        ctx->stream_head = (ctx->stream_head + 1) % STREAM_QUEUE_DEPTH;
        --ctx->stream_count;
        if (ret != 0) return -1;
    }
    ctx->stream_head = 0;
    return 0;
}

/* Called only on entry/recovery after VI has stopped fresh input. Leave no
 * pre-STR backlog that would be mistaken for the next wakeup's image. */
static int drain_transition(const char *boundary, int encoded)
{
    unsigned int n;
    for (n = 0; encoded && n < 256; ++n) {
        VENC_STREAM_S stream = {0};
        if (aov_pipeline_get_venc_stream(&stream, 100) != 0) break;
        int prime_ret = aov_record_prime_stream(&stream);
        int release_ret = aov_pipeline_release_venc_stream(&stream);
        if (prime_ret != 0 || release_ret != 0) return -1;
    }
    if (n == 256) return -1;
    AOV_LOG("%s: discarded %u queued transition streams", boundary, n);
    for (n = 0; n < 32; ++n) {
        VIDEO_FRAME_INFO_S frame = {0};
        if (aov_pipeline_get_detect_frame(&frame, 0) != 0) break;
        if (aov_pipeline_release_detect_frame(&frame) != 0) return -1;
    }
    return n == 32 ? -1 : 0;
}

/* ============================================================ */
/* Thread 3: detect_thread
 * HIGH FPS 时持续从 VPSS 子通道取帧推理；LOW FPS 时停在 work_cond。
 * ============================================================ */

static void *detect_thread(void *arg)
{
    aov_state_ctx_t *ctx = (aov_state_ctx_t *)arg;
    pthread_setname_np(pthread_self(), "aov_ai");

    AOV_LOG("detect_thread started");

    while (ctx->running) {
        if (!worker_begin(ctx, 4)) break;
        VIDEO_FRAME_INFO_S det_frame;
        memset(&det_frame, 0, sizeof(VIDEO_FRAME_INFO_S));

        aov_detect_result_s result = {0};
        int ret = aov_pipeline_get_detect_frame(&det_frame, 1000);
        if (ret == 0) {
            ret = aov_detect_run(&det_frame, &result);
            int release_ret = aov_pipeline_release_detect_frame(&det_frame);
            if (release_ret != 0) {
                AOV_ERR("HIGH FPS: AI frame release failed; stopping");
                ctx->running = 0;
                ret = release_ret;
            }
        }
        detection_overlay(ret, &result); /* SDK frame is already released. */
        /* 取帧/推理失败不计入连续无人帧，也不启动无人超时。 */
        detection_update(ctx, ret, result.person_count);

        worker_end(ctx, 4);
    }

    AOV_LOG("detect_thread exited");
    return NULL;
}

/* ============================================================ */
/* Thread 4: state_switch_thread */
/* ============================================================ */

static int prepare_mode(aov_state_ctx_t *ctx, int low, const char *reason)
{
    workers_pause(ctx);
    if (!ctx->running || drain_record_queue(ctx) != 0) return -1;
    /* Gating input alone leaves online VPSS jobs containing the old canvas.
     * Stop/restart the group after draining, so every new job snapshots the
     * updated bitmap. Startup follows the same boundary before encoding. */
    if (aov_pipeline_set_aov_mode(1) != 0 ||
        drain_transition("mode boundary", ctx->mode_initialized) != 0 ||
        aov_pipeline_set_vpss_running(0) != 0) return -1;
    if (aov_record_set_mode(low ? AOV_RECORD_LOW : AOV_RECORD_NORMAL, reason) != 0)
        return -1;
    if (aov_osd_update_time() != 0) return -1;
    if (aov_osd_set_mode(low) != 0) return -1;
    if (aov_osd_clear_detection() != 0) return -1;
    if (aov_pipeline_set_vpss_running(1) != 0 ||
        aov_pipeline_start_venc() != 0) return -1;
    struct timespec cutoff;
    /* This SDK timestamps VI/VPSS and SBM VENC with osal_gettimeofday(),
     * which uses ktime_get_raw_ts64(). Wall time is only for recording/OSD. */
    if (clock_gettime(CLOCK_MONOTONIC_RAW, &cutoff) != 0 || cutoff.tv_sec < 0) return -1;
    ctx->min_venc_pts = (uint64_t)cutoff.tv_sec * 1000000 + cutoff.tv_nsec / 1000;
    ctx->stream_wait_idr = 1;
    ctx->last_venc_sequence = 0;
    if (aov_pipeline_request_idr() != 0) return -1;
    AOV_LOG("mode boundary ready: label=%s, VPSS jobs rebuilt, "
            "PTS clock=CLOCK_MONOTONIC_RAW cutoff=%llu, waiting for fresh IDR",
            low ? "AOV MODE" : "NORMAL MODE", (unsigned long long)ctx->min_venc_pts);
    /* Keep continuous capture for the first LOW frame. SetAOVMode(1) stops
     * fresh input on CV184X; drain/retry after that could consume the only
     * available frame and then wait forever. Arm single-frame mode only after
     * the state thread has saved and synchronized a valid LOW frame. */
    if (aov_pipeline_set_aov_mode(0) != 0) return -1;
    ctx->low_continuous = low;
    ctx->mode_initialized = 1;
    ctx->state = low ? AOV_STATE_LOW_FPS : AOV_STATE_HIGH_FPS;
    ctx->no_target_start_ms = 0;
    ctx->button_hold_active = 0;
    return 0;
}

static void switch_to_high_fps(aov_state_ctx_t *ctx, const char *reason)
{
    aov_platform_pause_wdt(); /* Also covers AI/awake-button HIGH transitions. */
    AOV_LOG(">>> switching to HIGH FPS mode (%s)", reason);
    if (prepare_mode(ctx, 0, reason) != 0) {
        AOV_ERR("HIGH mode transition failed; stopping");
        ctx->running = 0;
        return;
    }
#if AOV_ENABLE_RTSP
    aov_rtsp_start();
#endif
    workers_resume(ctx);
}

#if AOV_DEBUG_NO_SUSPEND
static void switch_to_debug_high_fps(aov_state_ctx_t *ctx)
{
    aov_platform_pause_wdt();
    AOV_LOG(">>> switching to HIGH FPS mode (debug no-suspend direct)");
    if (aov_record_set_mode(AOV_RECORD_NORMAL, "debug") != 0 ||
        aov_osd_update_time() != 0 ||
        aov_osd_set_mode(0) != 0 ||
        aov_osd_clear_detection() != 0 ||
        aov_pipeline_set_vpss_running(1) != 0 ||
        aov_pipeline_start_venc() != 0) {
        AOV_ERR("debug HIGH direct start failed; stopping");
        ctx->running = 0;
        return;
    }

    struct timespec cutoff;
    if (clock_gettime(CLOCK_MONOTONIC_RAW, &cutoff) != 0 || cutoff.tv_sec < 0) {
        AOV_ERR("debug HIGH PTS cutoff failed; stopping");
        ctx->running = 0;
        return;
    }
    ctx->min_venc_pts = (uint64_t)cutoff.tv_sec * 1000000 + cutoff.tv_nsec / 1000;
    ctx->stream_wait_idr = 1;
    ctx->last_venc_sequence = 0;
    if (aov_pipeline_request_idr() != 0) {
        AOV_ERR("debug HIGH IDR request failed; stopping");
        ctx->running = 0;
        return;
    }
    ctx->low_continuous = 0;
    ctx->mode_initialized = 1;
    ctx->state = AOV_STATE_HIGH_FPS;
    ctx->no_target_start_ms = 0;
    ctx->button_hold_active = 0;
    AOV_LOG("debug HIGH direct ready: VPSS kept running, "
            "PTS clock=CLOCK_MONOTONIC_RAW cutoff=%llu, waiting for fresh IDR",
            (unsigned long long)ctx->min_venc_pts);
#if AOV_ENABLE_RTSP
    aov_rtsp_start();
#endif
    workers_resume(ctx);
}
#endif

static void switch_to_low_fps(aov_state_ctx_t *ctx)
{
    AOV_LOG(">>> switching to LOW FPS mode");
    workers_pause(ctx); /* RTSP stop must not race its current send call. */
    if (!ctx->running) return;
#if AOV_ENABLE_RTSP
    aov_rtsp_stop();
#endif
    if (prepare_mode(ctx, 1, "no_target") != 0) {
        AOV_ERR("LOW mode transition failed; stopping before STR");
        ctx->running = 0;
    }
}

static void button_event(aov_state_ctx_t *ctx, const char *origin)
{
    AOV_LOG("BUTTON event (%s)", origin);
    if (ctx->state == AOV_STATE_LOW_FPS) switch_to_high_fps(ctx, "button");
    else {
        ctx->no_target_start_ms = 0;
        AOV_LOG("BUTTON retrigger: extending HIGH until release + valid no-target timeout");
    }
    ctx->button_hold_active = 1;
}

static int high_no_target_timed_out(aov_state_ctx_t *ctx, unsigned long now)
{
    if (!ctx->detection_valid || ctx->person_count > 0) {
        ctx->no_target_start_ms = 0;
        return 0;
    }
    if (!ctx->no_target_start_ms) ctx->no_target_start_ms = now;
    return now - ctx->no_target_start_ms >= (unsigned long)ctx->cfg->no_target_timeout_ms;
}

static void *state_switch_thread(void *arg)
{
    aov_state_ctx_t *ctx = (aov_state_ctx_t *)arg;
    pthread_setname_np(pthread_self(), "aov_state");

    AOV_LOG("state_switch_thread started");

#if AOV_DEBUG_NO_SUSPEND
    /* 调试模式：始终 HIGH FPS 持续出流，不切 LOW、不 suspend */
    switch_to_debug_high_fps(ctx);

    while (ctx->running) {
        recording_clock_overlay();
        usleep(100 * 1000);
    }

    AOV_LOG("state_switch_thread exited (debug no-suspend mode)");
    return NULL;
#else
    /* 对齐 ipcamera_aov：先持续出流，完成连续 300 帧有效无人检测。 */
    int warming_up = ctx->cfg->startup_no_target_frames > 0;
    unsigned int last_warmup_report = 0;
    if (warming_up) {
        AOV_LOG("startup: waiting for %d consecutive valid no-target frames",
                ctx->cfg->startup_no_target_frames);
        switch_to_high_fps(ctx, "startup");
    } else {
        switch_to_low_fps(ctx);
    }
    unsigned long cycle = 0;
    int low_detect_done = 0;
    int low_person_count = 0;
    unsigned long low_cycle_started = 0;

    while (ctx->running) {
        recording_clock_overlay(); /* LOW wake/retry and HIGH 100ms poll alike. */
        if (aov_platform_take_button_event()) {
            button_event(ctx, "while awake");
            low_detect_done = 0;
            low_cycle_started = 0;
            if (!ctx->running) break;
        }
        if (ctx->state == AOV_STATE_LOW_FPS) {
            aov_low_profile_s profile = {.cycle = cycle + 1};
            struct timespec t_wake_done = {0};
            struct timespec t_get_ai0 = {0}, t_get_ai1 = {0};
            struct timespec t_ai1 = {0}, t_rel_ai1 = {0};
            struct timespec t_get_venc0 = {0}, t_get_venc1 = {0};
            struct timespec t_record1 = {0}, t_rel_venc1 = {0};
            struct timespec t_req_idr1 = {0};

            mark_time(&t_wake_done);
            if (!low_cycle_started) low_cycle_started = get_time_ms();
            if (get_time_ms() - low_cycle_started >= 10000) {
                AOV_ERR("LOW capture/IDR deadline exceeded; stopping before STR");
                ctx->running = 0;
                break;
            }
            /* 必须拿到有效检测帧；超时不能冒充检测完成。 */
            if (!low_detect_done) {
                VIDEO_FRAME_INFO_S frame = {0};
                if (AOV_LOG_DEBUG_ENABLED()) AOV_LOG("LOW cycle=%lu: get AI frame", cycle + 1);
                mark_time(&t_get_ai0);
                int ret = aov_pipeline_get_detect_frame(&frame, 3000);
                mark_time(&t_get_ai1);
                if (ret != 0) {
                    AOV_ERR("LOW cycle=%lu: get AI frame failed ret=%d, staying awake", cycle + 1, ret);
                    detection_overlay(ret, NULL);
                    usleep(10000);
                    continue;
                }
                if (AOV_LOG_DEBUG_ENABLED()) AOV_LOG("LOW cycle=%lu: run AI", cycle + 1);
                aov_detect_result_s result = {0};
                ret = aov_detect_run(&frame, &result);
                mark_time(&t_ai1);
                low_person_count = result.person_count;
                int release_ret = aov_pipeline_release_detect_frame(&frame);
                mark_time(&t_rel_ai1);
                detection_overlay(ret || release_ret, &result);
                if (AOV_LOG_DEBUG_ENABLED()) AOV_LOG("LOW cycle=%lu: AI ret=%d persons=%d release=%d",
                        cycle + 1, ret, low_person_count, release_ret);
                if (release_ret != 0) {
                    AOV_ERR("AI frame release failed; stopping to avoid STR with held frame");
                    ctx->running = 0;
                    break;
                }
                if (ret != 0) {
                    AOV_ERR("LOW cycle=%lu: AI failed ret=%d, retrying", cycle + 1, ret);
                    usleep(10000);
                    continue;
                }
                low_detect_done = 1;
                detection_update(ctx, 0, low_person_count);
            }

            /* Save the LOW frame that triggered detection before switching HIGH. */
            VENC_STREAM_S stream = {0};
            if (AOV_LOG_DEBUG_ENABLED()) AOV_LOG("LOW cycle=%lu: get VENC stream", cycle + 1);
            mark_time(&t_get_venc0);
            int get_ret = aov_pipeline_get_venc_stream(&stream, 3000);
            mark_time(&t_get_venc1);
            if (get_ret != 0) {
                AOV_ERR("LOW cycle=%lu: get VENC failed ret=%d, staying awake", cycle + 1, get_ret);
                usleep(10000);
                continue;
            }
            int record_ret;
            aov_record_stamp_s stamp;
            if (aov_record_get_stamp(&stream, &stamp) != 0) {
                record_ret = -1;
            } else if (ctx->min_venc_pts &&
                aov_record_pts_before(stamp.venc_pts, ctx->min_venc_pts)) {
                record_ret = aov_record_prime_stream(&stream) == 0 ? AOV_RECORD_WAIT_IDR : -1;
            } else {
                record_ret = aov_record_write_frame(&stream);
            }
            mark_time(&t_record1);
            int release_ret = aov_pipeline_release_venc_stream(&stream);
            mark_time(&t_rel_venc1);
            if (AOV_LOG_DEBUG_ENABLED()) AOV_LOG("LOW cycle=%lu: record ret=%d stream release=%d",
                    cycle + 1, record_ret, release_ret);
            if (record_ret < 0 || release_ret != 0) {
                AOV_ERR("LOW cycle=%lu: record ret=%d stream release=%d; stopping before STR",
                        cycle + 1, record_ret, release_ret);
                ctx->running = 0;
                break;
            }
            if (record_ret == AOV_RECORD_WAIT_IDR) {
                /* A resumed single frame may be non-IDR. Briefly restore
                 * capture to satisfy the request, without entering STR with
                 * a missing recording. Ordinary LOW cycles do not toggle. */
                if (!ctx->low_continuous) {
                    if (aov_pipeline_set_aov_mode(0) != 0) {
                        ctx->running = 0;
                        break;
                    }
                    ctx->low_continuous = 1;
                }
                if (aov_pipeline_request_idr() != 0) ctx->running = 0;
                continue;
            }
            if (AOV_LOG_DEBUG_ENABLED() || cycle == 0 ||
                (cycle + 1) % AOV_LOW_SUMMARY_INTERVAL == 0)
                AOV_LOG("LOW cycle=%lu: persons=%d, record buffered in RAM=%u/%d frames",
                        cycle + 1, low_person_count, aov_record_pending_frames(),
                        ctx->cfg->record_low_batch_frames);
            low_detect_done = 0;
            low_cycle_started = 0;
            ctx->min_venc_pts = 0;
            if (low_person_count > 0) {
                AOV_LOG("person detected (persons=%d), LOW frame saved; switching HIGH",
                        low_person_count);
                switch_to_high_fps(ctx, "person");
                continue;
            }
            if (!ctx->running) break;
            if (ctx->low_continuous) {
                if (aov_pipeline_set_aov_mode(1) != 0 ||
                    drain_transition("LOW entry", 1) != 0) {
                    AOV_ERR("LOW capture quiesce failed; stopping before STR");
                    ctx->running = 0;
                    break;
                }
                ctx->low_continuous = 0;
            }
            if (aov_pipeline_request_idr() != 0) {
                AOV_ERR("request IDR failed; stopping before STR");
                ctx->running = 0;
                break;
            }
            mark_time(&t_req_idr1);
            profile.wake_ms = elapsed_ms(&t_wake_done, &t_get_ai0);
            profile.get_ai_ms = elapsed_ms(&t_get_ai0, &t_get_ai1);
            profile.ai_ms = elapsed_ms(&t_get_ai1, &t_ai1);
            profile.release_ai_ms = elapsed_ms(&t_ai1, &t_rel_ai1);
            profile.get_venc_ms = elapsed_ms(&t_get_venc0, &t_get_venc1);
            profile.record_ms = elapsed_ms(&t_get_venc1, &t_record1);
            profile.release_venc_ms = elapsed_ms(&t_record1, &t_rel_venc1);
            profile.request_idr_ms = elapsed_ms(&t_rel_venc1, &t_req_idr1);
            aov_platform_set_low_profile(&profile);
            if (!ctx->running) break;
            if (AOV_LOG_DEBUG_ENABLED())
                AOV_LOG("LOW cycle=%lu: AI frame released, stream released, record accepted; suspending", cycle + 1);
            int suspend_ret = -1;
            /* A press during UART drain cancels STR while the LOW frame is
             * already complete. Retry only suspend, not single-frame capture. */
            for (;;) {
                if (!ctx->running) break;
                if (aov_platform_take_button_event()) {
                    button_event(ctx, "before STR");
                    break;
                }
                suspend_ret = aov_platform_suspend();
                if (suspend_ret != AOV_SUSPEND_BUTTON_PENDING) break;
                usleep(20000);
            }
            if (!ctx->running) break;
            if (ctx->state == AOV_STATE_HIGH_FPS) continue;
            if (suspend_ret != 0) {
                AOV_ERR("STR failed ret=%d; stopping instead of reusing a completed LOW capture", suspend_ret);
                ctx->running = 0;
                break;
            }
            ++cycle;
            aov_wakeup_info_s wake;
            if (aov_platform_take_wakeup(&wake) != 1) {
                AOV_ERR("missing fresh STR wakeup record; stopping");
                ctx->running = 0;
                break;
            }
            if (wake.sources & AOV_WAKEUP_BUTTON) button_event(ctx, "STR wakeup");
            else if (ctx->cfg->pir_gpio_num >= 0 &&
                     aov_platform_gpio_read(ctx->cfg->pir_gpio_num) == 1) {
                AOV_LOG("PIR level business event after STR (separate from hardware wake source)");
                switch_to_high_fps(ctx, "pir_level");
            }
        } else {
            /* 高帧率模式：按周期轮询 person_count，无目标超时切 LOW */
            usleep(100 * 1000);

            /* A held key does not repeatedly open segments or allow STR. */
            if (aov_platform_button_is_pressed()) {
                ctx->button_hold_active = 1;
                ctx->no_target_start_ms = 0;
                continue;
            }
            if (aov_platform_take_button_event()) button_event(ctx, "while HIGH");

            if (warming_up) {
                unsigned int frames = ctx->no_target_frames;
                if (frames < last_warmup_report || frames >= last_warmup_report + 30) {
                    AOV_LOG("startup: valid no-target frames=%u/%d",
                            frames, ctx->cfg->startup_no_target_frames);
                    last_warmup_report = frames;
                }
                if (ctx->detection_valid && frames >= (unsigned int)ctx->cfg->startup_no_target_frames) {
                    AOV_LOG("startup complete: %u valid no-target frames", frames);
                    warming_up = 0;
                    if (!ctx->button_hold_active) {
                        switch_to_low_fps(ctx);
                        continue;
                    }
                    AOV_LOG("startup BUTTON hold: waiting for valid no-target timeout after release");
                } else {
                    continue;
                }
            }

            unsigned long now = get_time_ms();
            if (high_no_target_timed_out(ctx, now)) {
                AOV_LOG("no target for %lu ms, switching to low fps", now - ctx->no_target_start_ms);
                switch_to_low_fps(ctx);
            }
        }
    }

    AOV_LOG("state_switch_thread exited");
    return NULL;
#endif
}

/* ============================================================ */
/* 公共接口 */
/* ============================================================ */

int aov_state_init(const AOV_CONFIG_S *cfg)
{
    if (!cfg) return -1;
    memset(&g_ctx, 0, sizeof(aov_state_ctx_t));
    g_ctx.cfg = cfg;
    atomic_init(&g_ctx.state, AOV_STATE_LOW_FPS);
    atomic_init(&g_ctx.running, 1);
    atomic_init(&g_ctx.person_count, 0);
    atomic_init(&g_ctx.detection_valid, 0);
    atomic_init(&g_ctx.no_target_frames, 0);

    /* 初始化同步原语 */
    if (pthread_cond_init(&g_ctx.stream_cond, NULL) != 0) return -1;
    if (pthread_mutex_init(&g_ctx.stream_lock, NULL) != 0) goto err_stream_cond;
    if (pthread_mutex_init(&g_ctx.work_lock, NULL) != 0) goto err_stream_lock;
    if (pthread_cond_init(&g_ctx.work_cond, NULL) != 0) goto err_work_lock;
    g_ctx.workers_paused = 1; /* The state thread establishes OSD/record mode first. */

    /* 创建四个工作线程 */
    if (pthread_create(&g_ctx.tid_get_frame, NULL, get_frame_thread, &g_ctx) != 0) goto err_threads;
    ++g_ctx.threads_started;
    if (pthread_create(&g_ctx.tid_consume, NULL, stream_consume_thread, &g_ctx) != 0) goto err_threads;
    ++g_ctx.threads_started;
    if (pthread_create(&g_ctx.tid_detect, NULL, detect_thread, &g_ctx) != 0) goto err_threads;
    ++g_ctx.threads_started;
    if (pthread_create(&g_ctx.tid_switch, NULL, state_switch_thread, &g_ctx) != 0) goto err_threads;
    ++g_ctx.threads_started;

    AOV_LOG("state machine initialized (4 threads)");
    return 0;
err_threads:
    AOV_ERR("thread creation failed");
    aov_state_stop();
    return -1;
err_work_lock:
    pthread_mutex_destroy(&g_ctx.work_lock);
err_stream_lock:
    pthread_mutex_destroy(&g_ctx.stream_lock);
err_stream_cond:
    pthread_cond_destroy(&g_ctx.stream_cond);
    return -1;
}

void aov_state_run(void)
{
    AOV_LOG("state machine running, press Ctrl+C to exit");

    /* 主线程阻塞，等待 running 标志被清除 */
    while (g_ctx.running) {
        sleep(1);
    }
}

void aov_state_stop(void)
{
    AOV_LOG("stopping state machine...");

    g_ctx.running = 0;
    workers_resume(&g_ctx);

    /* Wake any stream consumer waiting on the FIFO. */
    pthread_mutex_lock(&g_ctx.stream_lock);
    pthread_cond_broadcast(&g_ctx.stream_cond);
    pthread_mutex_unlock(&g_ctx.stream_lock);

    /* 等待所有线程退出 */
    if (g_ctx.threads_started >= 1) pthread_join(g_ctx.tid_get_frame, NULL);
    if (g_ctx.threads_started >= 2) pthread_join(g_ctx.tid_consume, NULL);
    if (g_ctx.threads_started >= 3) pthread_join(g_ctx.tid_detect, NULL);
    if (g_ctx.threads_started >= 4) pthread_join(g_ctx.tid_switch, NULL);
    g_ctx.threads_started = 0;

    /* Preserve complete frames already copied before the stop request. */
    if (drain_record_queue(&g_ctx) != 0)
        AOV_ERR("pending recording frames could not be finalized");
    clear_stream_queue(&g_ctx);

    /* 销毁同步原语 */
    pthread_cond_destroy(&g_ctx.stream_cond);
    pthread_mutex_destroy(&g_ctx.stream_lock);
    pthread_cond_destroy(&g_ctx.work_cond);
    pthread_mutex_destroy(&g_ctx.work_lock);

    AOV_LOG("state machine stopped");
}

aov_state_e aov_state_get(void)
{
    return g_ctx.state;
}

int aov_state_is_running(void)
{
    return g_ctx.running;
}
