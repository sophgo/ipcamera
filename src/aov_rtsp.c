#include "aov_config.h"

#if AOV_ENABLE_RTSP
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

#include "aov_rtsp.h"
#include "cvi_rtsp/rtsp.h"

#define AOV_LOG_TAG "AOV_RTSP"
#include "aov_log.h"

static CVI_RTSP_CTX     *g_rtsp_ctx = NULL;
static CVI_RTSP_SESSION *g_rtsp_session = NULL;
static int               g_rtsp_running = 0;

int aov_rtsp_init(int port)
{
    CVI_RTSP_CONFIG config = {0};
    config.port = port;

    int ret = CVI_RTSP_Create(&g_rtsp_ctx, &config);
    if (ret != 0) {
        AOV_ERR("CVI_RTSP_Create failed: %d", ret);
        return -1;
    }

    /* 创建 session（H.264 视频） */
    CVI_RTSP_SESSION_ATTR attr;
    memset(&attr, 0, sizeof(CVI_RTSP_SESSION_ATTR));
    snprintf(attr.name, sizeof(attr.name), "live0");
    attr.video.codec = RTSP_VIDEO_H264;
    attr.video.bitrate = 2048;

    ret = CVI_RTSP_CreateSession(g_rtsp_ctx, &attr, &g_rtsp_session);
    if (ret != 0) {
        AOV_ERR("CVI_RTSP_CreateSession failed: %d", ret);
        CVI_RTSP_Destroy(&g_rtsp_ctx);
        g_rtsp_ctx = NULL;
        return -1;
    }

    AOV_LOG("RTSP init done (port: %d, url: rtsp://<ip>:%d/live0)", port, port);
    return 0;
}

void aov_rtsp_deinit(void)
{
    if (g_rtsp_running) {
        aov_rtsp_stop();
    }

    if (g_rtsp_session && g_rtsp_ctx) {
        CVI_RTSP_DestroySession(g_rtsp_ctx, g_rtsp_session);
        g_rtsp_session = NULL;
    }

    if (g_rtsp_ctx) {
        CVI_RTSP_Destroy(&g_rtsp_ctx);
        g_rtsp_ctx = NULL;
    }

    AOV_LOG("RTSP deinit done");
}

int aov_rtsp_start(void)
{
    if (g_rtsp_running) {
        return 0;
    }

    if (!g_rtsp_ctx) {
        AOV_ERR("RTSP not initialized");
        return -1;
    }

    int ret = CVI_RTSP_Start(g_rtsp_ctx);
    if (ret != 0) {
        AOV_ERR("CVI_RTSP_Start failed: %d", ret);
        return -1;
    }

    g_rtsp_running = 1;
    AOV_LOG("RTSP service started");
    return 0;
}

void aov_rtsp_stop(void)
{
    if (!g_rtsp_running) {
        return;
    }

    if (g_rtsp_ctx) {
        CVI_RTSP_Stop(g_rtsp_ctx);
    }

    g_rtsp_running = 0;
    AOV_LOG("RTSP service stopped");
}

int aov_rtsp_send_frame(VENC_STREAM_S *stream)
{
    if (!g_rtsp_running || !g_rtsp_ctx || !g_rtsp_session) {
        return -1;
    }

    if (!stream || !stream->pstPack || stream->u32PackCount == 0) {
        return -1;
    }

    CVI_RTSP_DATA data;
    memset(&data, 0, sizeof(CVI_RTSP_DATA));

    /* 填充 data blocks */
    unsigned int block_cnt = 0;
    for (unsigned int i = 0; i < stream->u32PackCount && block_cnt < CVI_RTSP_DATA_MAX_BLOCK; i++) {
        unsigned int offset = stream->pstPack[i].u32Offset;
        unsigned int len = stream->pstPack[i].u32Len - offset;
        if (len > 0) {
            data.dataPtr[block_cnt] = stream->pstPack[i].pu8Addr + offset;
            data.dataLen[block_cnt] = len;
            block_cnt++;
        }
    }

    data.blockCnt = block_cnt;

    int ret = CVI_RTSP_WriteFrame(g_rtsp_ctx, g_rtsp_session->video, &data);
    return (ret == 0) ? 0 : -1;
}

int aov_rtsp_is_running(void)
{
    return g_rtsp_running;
}
#endif /* AOV_ENABLE_RTSP */
