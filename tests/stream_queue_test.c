#include <assert.h>
#include "../src/aov_state.c"
static int generated, target_count, oversized, empty_first, fail_release, written, idrs, boundary;
int aov_pipeline_get_venc_stream(VENC_STREAM_S *stream, int timeout) {
    (void)timeout;
    if (generated >= target_count) { g_ctx.running = 0; return -1; }
    int number = generated++;
    stream->pstPack = calloc(2, sizeof(VENC_PACK_S));
    assert(stream->pstPack);
    stream->u32PackCount = 2; stream->u32Seq = 100 + number;
    if (number == 0 && empty_first) return 0;
    size_t bytes = oversized ? AOV_RECORD_MAX_FRAME_BYTES + 1u : 700u * 1024u;
    stream->pstPack[1].pu8Addr = malloc(bytes); assert(stream->pstPack[1].pu8Addr);
    memset(stream->pstPack[1].pu8Addr, 0xA5, bytes);
    stream->pstPack[1].pu8Addr[0] = 0; stream->pstPack[1].pu8Addr[1] = 0;
    stream->pstPack[1].pu8Addr[2] = 1; stream->pstPack[1].pu8Addr[3] = number % 5 == 0 ? 0x65 : 0x41;
    stream->pstPack[1].u32Len = bytes;
    if (boundary) stream->pstPack[1].u64PTS = (uint32_t)(boundary + number * 1000);
    return 0;
}
int aov_pipeline_release_venc_stream(VENC_STREAM_S *stream) {
    free(stream->pstPack[1].pu8Addr); free(stream->pstPack); stream->pstPack = NULL;
    return fail_release ? -1 : 0;
}
int aov_pipeline_request_idr(void) { ++idrs; return 0; }
int aov_rtsp_is_running(void) { assert(AOV_ENABLE_RTSP); return 0; }
int aov_rtsp_send_frame(VENC_STREAM_S *s) { (void)s; return 0; }
int __wrap_aov_record_write_data(const uint8_t *data, size_t length, const aov_record_stamp_s *stamp) {
    assert(data && length == 700u * 1024u && stamp->sequence >= 100);
    assert(data[length - 1] == 0xA5); ++written; return 0;
}
static void setup(void) {
    static AOV_CONFIG_S cfg;
    cfg = aov_config_get_default();
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.cfg = &cfg;
    atomic_init(&g_ctx.running, 1);
    assert(pthread_mutex_init(&g_ctx.stream_lock, NULL) == 0);
    assert(pthread_cond_init(&g_ctx.stream_cond, NULL) == 0);
    assert(pthread_mutex_init(&g_ctx.work_lock, NULL) == 0);
    assert(pthread_cond_init(&g_ctx.work_cond, NULL) == 0);
    generated = oversized = empty_first = fail_release = written = idrs = 0;
    boundary = 0;
}
static void teardown(void) {
    clear_stream_queue(&g_ctx);
    assert(!g_ctx.stream_count);
    for (int i = 0; i < STREAM_QUEUE_DEPTH; ++i) assert(!g_ctx.stream_queue[i].data);
    pthread_mutex_destroy(&g_ctx.stream_lock); pthread_cond_destroy(&g_ctx.stream_cond);
    pthread_mutex_destroy(&g_ctx.work_lock); pthread_cond_destroy(&g_ctx.work_cond);
}
int main(void) {
    setup(); target_count = 1; get_frame_thread(&g_ctx);
    assert(g_ctx.stream_count == 1 && g_ctx.stream_queue[0].size == 700u * 1024u);
    assert(drain_record_queue(&g_ctx) == 0 && written == 1 && !g_ctx.stream_count); teardown();
    setup(); target_count = STREAM_QUEUE_DEPTH + 3; get_frame_thread(&g_ctx);
    assert(idrs == 0 && g_ctx.stream_count == 3);
    assert(g_ctx.stream_queue[0].stamp.sequence == 100 + STREAM_QUEUE_DEPTH);
    assert(drain_record_queue(&g_ctx) == 0 && written == 3); teardown();
    setup(); target_count = 2; empty_first = 1; get_frame_thread(&g_ctx);
    assert(g_ctx.stream_count == 1 && generated == 2); teardown();
    setup(); target_count = 1; oversized = 1; get_frame_thread(&g_ctx);
    assert(g_ctx.stream_count == 0 && !g_ctx.running); teardown();
    setup(); target_count = 1; fail_release = 1; get_frame_thread(&g_ctx);
    assert(g_ctx.stream_count == 0 && !g_ctx.running); teardown();
    setup(); target_count = 7;
    g_ctx.min_venc_pts = UINT64_C(1607775132000000);
    boundary = (uint32_t)(g_ctx.min_venc_pts - 1000);
    g_ctx.stream_wait_idr = 1;
    get_frame_thread(&g_ctx);
    assert(idrs == 1 && !g_ctx.min_venc_pts && g_ctx.stream_count == 2);
    assert(g_ctx.stream_queue[0].stamp.sequence == 105);
    assert(drain_record_queue(&g_ctx) == 0 && written == 2); teardown();
    return 0;
}
