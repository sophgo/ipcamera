/* Exercise the actual state transition and OSD renderer with an online-job
 * model: changing the region does not change already prepared VPSS jobs. */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <time.h>
static uint64_t test_raw_us = UINT64_C(148334425);
static uint64_t test_wall_us = UINT64_C(1609459200123000);
static int fail_raw_clock;
static int test_clock_gettime(clockid_t clock, struct timespec *out)
{
    if (clock != CLOCK_MONOTONIC_RAW && clock != CLOCK_REALTIME)
        return clock_gettime(clock, out);
    if (clock == CLOCK_MONOTONIC_RAW && fail_raw_clock) { errno = EIO; return -1; }
    uint64_t us = clock == CLOCK_MONOTONIC_RAW ? test_raw_us : test_wall_us;
    *out = (struct timespec){us / 1000000, (us % 1000000) * 1000};
    return 0;
}
static time_t test_time(time_t *out)
{ time_t now = test_wall_us / 1000000; if (out) *out = now; return now; }
#define time test_time
#define clock_gettime test_clock_gettime
#include "../src/aov_state.c"
#include "../src/aov_osd.c"
#undef time
#undef clock_gettime

static int gated, vpss_running = 1, venc_started, old_streams, released;
static int mode, fail_restart, bitmap_updates, starts;
static int record_mode_updates, rtsp_starts;
static int timer_pauses;
static int live_streams, live_sequence, live_pts_32, boundary_idrs;
static char record_reason[32];
static uint16_t canvas[OSD_WIDTH * OSD_HEIGHT];
static uint16_t job_canvas[OSD_WIDTH * OSD_HEIGHT];
static RGN_CANVAS_CMPR_ATTR_S box_attr;
static RGN_CMPR_OBJ_ATTR_S box_objs[AOV_DETECT_MAX_BOXES];

CVI_S32 CVI_RGN_Create(RGN_HANDLE handle, const RGN_ATTR_S *attr)
{ (void)handle; assert(attr->unAttr.stOverlay.u32CanvasNum == 2); return CVI_SUCCESS; }
CVI_S32 CVI_RGN_AttachToChn(RGN_HANDLE h, const MMF_CHN_S *c, const RGN_CHN_ATTR_S *a)
{ (void)h; (void)c; assert(a->bShow); return CVI_SUCCESS; }
CVI_S32 CVI_RGN_SetBitMap(RGN_HANDLE h, const BITMAP_S *bitmap)
{
    /* Only the initial region creation may update a running group. */
    assert(!venc_started || !vpss_running);
    if (h == OSD_HANDLE) memcpy(canvas, bitmap->pData, sizeof(canvas));
    else assert(h == OSD_TIME_HANDLE);
    ++bitmap_updates;
    return CVI_SUCCESS;
}
CVI_S32 CVI_RGN_DetachFromChn(RGN_HANDLE h, const MMF_CHN_S *c)
{ (void)h; (void)c; return CVI_SUCCESS; }
CVI_S32 CVI_RGN_Destroy(RGN_HANDLE h) { (void)h; return CVI_SUCCESS; }
CVI_S32 CVI_RGN_GetCanvasInfo(RGN_HANDLE h, RGN_CANVAS_INFO_S *c)
{ assert(h == OSD_BOX_HANDLE); c->pstCanvasCmprAttr = &box_attr; c->pstObjAttr = box_objs; return 0; }
CVI_S32 CVI_RGN_UpdateCanvas(RGN_HANDLE h)
{ assert(h == OSD_BOX_HANDLE && !box_attr.u32ObjNum); return 0; }

int aov_pipeline_set_aov_mode(int enable)
{
    if (!enable) {
        assert(vpss_running && venc_started);
        assert(memcmp(canvas, job_canvas, sizeof(canvas)) == 0);
        assert(mode == g_low);
    }
    gated = enable;
    return 0;
}
int aov_pipeline_get_venc_stream(VENC_STREAM_S *stream, int timeout)
{
    if (live_streams) {
        assert(!gated && venc_started && timeout == 3000);
        if (live_sequence == 2) { g_ctx.running = 0; return -1; }
        stream->pstPack = calloc(1, sizeof(*stream->pstPack));
        assert(stream->pstPack);
        static const uint8_t idr[] = {0, 0, 1, 0x65, 0x88, 0xa5};
        stream->pstPack[0].pu8Addr = malloc(sizeof(idr));
        assert(stream->pstPack[0].pu8Addr);
        memcpy(stream->pstPack[0].pu8Addr, idr, sizeof(idr));
        stream->pstPack[0].u32Len = sizeof(idr);
        uint64_t pts = live_sequence ? test_raw_us + 1000 : test_raw_us - 1000;
        stream->pstPack[0].u64PTS = live_pts_32 ? (uint32_t)pts : pts;
        stream->u32PackCount = 1;
        stream->u32Seq = 200 + live_sequence++;
        return 0;
    }
    assert(gated && venc_started && timeout == 100);
    if (!old_streams) return -1;
    --old_streams; stream->u32Seq = 100 + old_streams;
    return 0;
}
int aov_pipeline_release_venc_stream(VENC_STREAM_S *stream)
{
    if (stream->pstPack) { free(stream->pstPack[0].pu8Addr); free(stream->pstPack); }
    ++released;
    return 0;
}
int __wrap_aov_record_prime_stream(const VENC_STREAM_S *stream) { (void)stream; return 0; }
int aov_pipeline_get_detect_frame(VIDEO_FRAME_INFO_S *frame, int timeout)
{ (void)frame; assert(gated && !timeout); return -1; }
int aov_pipeline_release_detect_frame(VIDEO_FRAME_INFO_S *frame)
{ (void)frame; return 0; }
int aov_pipeline_set_vpss_running(int running)
{
    assert(gated && !old_streams);
    if (running && fail_restart) return -1;
    vpss_running = running;
    if (running) memcpy(job_canvas, canvas, sizeof(canvas));
    else memset(job_canvas, 0, sizeof(job_canvas));
    return 0;
}
int aov_pipeline_start_venc(void)
{
    assert(gated && vpss_running);
    if (!venc_started) ++starts;
    venc_started = 1;
    return 0;
}
int aov_pipeline_request_idr(void)
{ assert(venc_started && (gated || live_streams)); ++boundary_idrs; return 0; }
int __wrap_aov_record_set_mode(aov_record_mode_e value, const char *reason)
{
    assert(!vpss_running && gated && reason);
    mode = value; ++record_mode_updates;
    snprintf(record_reason, sizeof(record_reason), "%s", reason);
    return 0;
}
int __wrap_aov_record_write_data(const uint8_t *data, size_t size, const aov_record_stamp_s *stamp)
{ (void)data; (void)size; (void)stamp; assert(0); return -1; }
int aov_rtsp_is_running(void) { assert(AOV_ENABLE_RTSP); return 0; }
int aov_rtsp_send_frame(VENC_STREAM_S *stream) { (void)stream; return 0; }
int aov_rtsp_start(void) { ++rtsp_starts; return 0; }
void aov_platform_pause_wdt(void) { ++timer_pauses; }

static void test_pts_boundaries(void)
{
    for (int width = 0; width < 2; ++width) {
        for (int scenario = 0; scenario < 5; ++scenario) {
            if (scenario == 0) {
                test_raw_us = UINT64_C(148334425);
                test_wall_us = UINT64_C(1609459200123000);
            } else if (scenario == 1) {
                test_raw_us += 10000;
                test_wall_us += UINT64_C(86400000000); /* Forward date correction. */
            } else if (scenario == 2) {
                test_raw_us += 10000;
                test_wall_us -= UINT64_C(604800000000); /* Backward date correction. */
            } else if (scenario == 3) {
                test_raw_us += 10000; /* RAW advances only while awake. */
                test_wall_us += UINT64_C(600000000); /* STR wall-clock advance. */
            } else {
                test_raw_us = (uint64_t)UINT32_MAX + 500; /* Counter wrap. */
            }
            assert(!prepare_mode(&g_ctx, 1, "no_target"));
            assert(g_ctx.min_venc_pts == test_raw_us);
            uint64_t old_pts = test_raw_us - 1000, fresh_pts = test_raw_us + 1000;
            if (width) { old_pts = (uint32_t)old_pts; fresh_pts = (uint32_t)fresh_pts; }
            assert(aov_record_pts_before(old_pts, g_ctx.min_venc_pts));
            assert(!aov_record_pts_before(fresh_pts, g_ctx.min_venc_pts));
            char expected[sizeof(g_time_label)];
            time_t second = test_wall_us / 1000000;
            struct tm local;
            assert(localtime_r(&second, &local));
            assert(strftime(expected, sizeof(expected), "%Y-%m-%d %H:%M:%S", &local));
            assert(!strcmp(g_time_label, expected)); /* Date remains wall time. */

            assert(!prepare_mode(&g_ctx, 0, "person"));
            assert(g_ctx.min_venc_pts == test_raw_us);
            workers_resume(&g_ctx);
            live_streams = 1; live_sequence = 0; live_pts_32 = width;
            int requests = boundary_idrs;
            get_frame_thread(&g_ctx);
            assert(live_sequence == 2 && boundary_idrs == requests + 1);
            assert(!g_ctx.min_venc_pts && !g_ctx.stream_wait_idr && g_ctx.stream_count == 1);
            assert(g_ctx.stream_queue[0].stamp.sequence == 201);
            clear_stream_queue(&g_ctx);
            live_streams = 0; g_ctx.running = 1;
        }
    }
    puts("RAW cutoff, LOW/HIGH stale/fresh IDR, wall correction, STR and 32/64-bit wrap: PASS");
}

int main(void)
{
    AOV_CONFIG_S cfg = aov_config_get_default();
    assert(aov_osd_init(&cfg, 0, 0) == 0);
    memcpy(job_canvas, canvas, sizeof(canvas));
    g_ctx.cfg = &cfg;
    atomic_init(&g_ctx.running, 1);
    pthread_mutex_init(&g_ctx.work_lock, NULL);
    pthread_cond_init(&g_ctx.work_cond, NULL);
    pthread_mutex_init(&g_ctx.stream_lock, NULL);
    pthread_cond_init(&g_ctx.stream_cond, NULL);
    assert(prepare_mode(&g_ctx, 0, "startup") == 0);
    assert(starts == 1 && released == 0 && g_ctx.stream_wait_idr);
    assert(g_ctx.min_venc_pts && !gated && !g_ctx.low_continuous);
    assert(g_ctx.min_venc_pts == test_raw_us);
    for (int n = 0; n < 8; ++n) {
        int low = !(n & 1);
        old_streams = 10;
        assert(prepare_mode(&g_ctx, low, low ? "no_target" : "person") == 0);
        assert(mode == low && g_low == low && starts == 1);
        assert(g_ctx.low_continuous == low && g_ctx.stream_count == 0);
    }
    assert(released == 80 && bitmap_updates == 10);

    old_streams = 2;
    assert(prepare_mode(&g_ctx, 1, "no_target") == 0);
    old_streams = 2;
    button_event(&g_ctx, "STR wakeup");
    assert(g_ctx.running && g_ctx.state == AOV_STATE_HIGH_FPS);
    assert(!g_low && mode == AOV_RECORD_NORMAL && !strcmp(record_reason, "button"));
    assert(g_ctx.button_hold_active && rtsp_starts == AOV_ENABLE_RTSP && starts == 1);
    assert(timer_pauses == 1); /* HIGH transition stops WDT before other work. */
    int updates = bitmap_updates, modes = record_mode_updates;
    g_ctx.detection_valid = 1; g_ctx.person_count = 0;
    assert(!high_no_target_timed_out(&g_ctx, 1000));
    assert(!high_no_target_timed_out(&g_ctx, 5999));
    assert(high_no_target_timed_out(&g_ctx, 6000));
    button_event(&g_ctx, "while HIGH");
    assert(!g_ctx.no_target_start_ms && g_ctx.button_hold_active);
    assert(bitmap_updates == updates && record_mode_updates == modes && rtsp_starts == AOV_ENABLE_RTSP);
    assert(!high_no_target_timed_out(&g_ctx, 7000));
    g_ctx.detection_valid = 0;
    assert(!high_no_target_timed_out(&g_ctx, 13000) && !g_ctx.no_target_start_ms);
    g_ctx.detection_valid = 1;
    assert(!high_no_target_timed_out(&g_ctx, 14000));
    g_ctx.person_count = 1;
    assert(!high_no_target_timed_out(&g_ctx, 20000) && !g_ctx.no_target_start_ms);
    g_ctx.person_count = 0;
    assert(!high_no_target_timed_out(&g_ctx, 21000));
    assert(high_no_target_timed_out(&g_ctx, 26000));
    test_pts_boundaries();
    fail_raw_clock = 1;
    assert(prepare_mode(&g_ctx, 0, "person") == -1 && gated);
    fail_raw_clock = 0;
    fail_restart = 1;
    old_streams = 3;
    assert(prepare_mode(&g_ctx, 1, "no_target") == -1);
    assert(gated && !vpss_running); /* Failed boundary cannot resume capture. */
    aov_osd_deinit();
    pthread_cond_destroy(&g_ctx.work_cond);
    pthread_mutex_destroy(&g_ctx.work_lock);
    pthread_cond_destroy(&g_ctx.stream_cond);
    pthread_mutex_destroy(&g_ctx.stream_lock);
    puts("startup + 8 OSD boundaries + BUTTON/record/HIGH retrigger/timeout + restart failure: PASS");
    return 0;
}
