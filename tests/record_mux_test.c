#include <assert.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <libavformat/avformat.h>
#include <libavutil/log.h>
#include "aov_record.h"

static uint64_t now_ns = UINT64_C(10000000000);
static int mux_warnings;

int __real_clock_gettime(clockid_t clock, struct timespec *ts);
int __wrap_clock_gettime(clockid_t clock, struct timespec *ts)
{
    if (clock != CLOCK_BOOTTIME && clock != CLOCK_REALTIME)
        return __real_clock_gettime(clock, ts);
    uint64_t value = now_ns;
    if (clock == CLOCK_REALTIME) value += UINT64_C(1607775132000000000);
    ts->tv_sec = value / UINT64_C(1000000000);
    ts->tv_nsec = value % UINT64_C(1000000000);
    return 0;
}

static void log_check(void *ctx, int level, const char *fmt, va_list args)
{
    if (level <= AV_LOG_WARNING) ++mux_warnings;
    av_log_default_callback(ctx, level, fmt, args);
}

int main(int argc, char **argv)
{
    assert(argc == 4);
    AVFormatContext *input = NULL;
    assert(avformat_open_input(&input, argv[1], NULL, NULL) == 0);
    assert(avformat_find_stream_info(input, NULL) >= 0);
    AVPacket frames[300];
    memset(frames, 0, sizeof(frames));
    for (int i = 0; i < 300; ++i) assert(av_read_frame(input, &frames[i]) == 0);
    avformat_close_input(&input);
    assert(aov_record_is_idr(frames[0].data, frames[0].size));

    /* Compare full and truncated capture clocks on both sides of a wrap. */
    uint64_t cutoff = UINT64_C(1607775132000000);
    assert(aov_record_pts_before(cutoff - 1, cutoff));
    assert(!aov_record_pts_before(cutoff, cutoff));
    assert(aov_record_pts_before((uint32_t)(cutoff - 1), cutoff));
    assert(!aov_record_pts_before((uint32_t)(cutoff + 1), cutoff));
    cutoff = UINT64_C(1) << 32;
    assert(aov_record_pts_before(UINT32_MAX - 50, cutoff + 20));
    assert(!aov_record_pts_before(20, cutoff - 50));
    assert(!aov_record_pts_before(0, cutoff));

    AOV_CONFIG_S cfg = aov_config_get_default();
    cfg.wakeup_interval_ms = 1000; /* This fixture uses a 1s LOW timeline. */
    cfg.main_width = 320;
    cfg.main_height = 180;
    cfg.record_path = argv[2];
    cfg.record_segment_seconds = 2;
    int low = !strncmp(argv[3], "low", 3) || !strncmp(argv[3], "partial", 7);
    int mixed = !strcmp(argv[3], "mixed");
    if (low || mixed) cfg.record_segment_seconds = 60;
    cfg.record_time_lapse = !strcmp(argv[3], "low_lapse");
    av_log_set_callback(log_check);
    assert(aov_record_init(&cfg) == 0);
    if (low) assert(aov_record_set_mode(AOV_RECORD_LOW, "no_target") == 0);
    const int low_ms[] = {0, 50, 1050, 2450, 2550, 6550};
    int count = !strcmp(argv[3], "partial1") ? 1 : mixed ? 66 : low ? 6 : 300;
    uint64_t origin = !strcmp(argv[3], "wide") ? cutoff * 1000000 : UINT32_MAX - 200000;
    for (int n = 0; n < count; ++n) {
        uint64_t capture_us = (uint64_t)n * 1000000 / 30;
        if (!strcmp(argv[3], "gap") && n >= 10) capture_us += 5000000;
        if (!strcmp(argv[3], "tiny")) capture_us = (uint64_t)n * 1000;
        uint64_t boot_ms = low ? low_ms[n] : capture_us / 1000;
        if (!strcmp(argv[3], "low_regular")) boot_ms = n * 1000;
        int picture = low ? 0 : n;
        if (mixed) {
            if (n == 30 || n == 63)
                assert(aov_record_set_mode(AOV_RECORD_LOW, "no_target") == 0);
            if (n == 33) assert(aov_record_set_mode(AOV_RECORD_NORMAL, "person") == 0);
            if (n >= 30 && n < 33) { boot_ms = 1000 + (n - 30) * 1000; picture = 0; }
            else if (n >= 33 && n < 63) { boot_ms = 4000 + (n - 33) * 1000 / 30; picture = n - 33; }
            else if (n >= 63) { boot_ms = 5000 + (n - 63) * 1000; picture = 0; }
            capture_us = boot_ms * 1000;
        }
        /* Delivery backlog increases sharply, then drains; capture cadence
         * stays at 30fps. The MP4 must not switch to the delivery clock. */
        if (!strcmp(argv[3], "backlog") && n >= 10)
            boot_ms += n < 100 ? 3000 : 3000 - (n - 100) * 10;
        now_ns = UINT64_C(10000000000) + boot_ms * 1000000;
        aov_record_stamp_s stamp = {
            .boottime_ns = now_ns,
            .realtime_ns = UINT64_C(1607775132000000000) + now_ns,
            .venc_pts = !strcmp(argv[3], "wide") ? origin + capture_us : (uint32_t)(origin + capture_us),
            .sequence = n + 100,
        };
        /* A media clock reset must not generate 1ms catch-up timestamps. */
        if (!strcmp(argv[3], "reset") && n >= 100) stamp.venc_pts = (n - 100) * 33333;
        if (!strcmp(argv[3], "wall_step") && n >= 100) {
            stamp.venc_pts += UINT32_C(10000000);
            stamp.realtime_ns += UINT64_C(10000000000);
        }
        AVPacket *packet = &frames[picture];
        assert(aov_record_write_data(packet->data, packet->size, &stamp) >= 0);
        if (low || (mixed && ((n >= 30 && n < 33) || n >= 63)))
            assert(aov_record_flush() == 0);
    }
    if (!strncmp(argv[3], "partial", 7)) _exit(mux_warnings ? 1 : 0);
    assert(aov_record_close() == 0);
    for (int i = 0; i < 300; ++i) av_packet_unref(&frames[i]);
    assert(mux_warnings == 0);
    return 0;
}
