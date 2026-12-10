#ifndef __AOV_PIPELINE_H__
#define __AOV_PIPELINE_H__

#include "aov_config.h"
#include "cvi_comm_video.h"
#include "cvi_comm_venc.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 初始化多媒体 pipeline（VI/VPSS/VENC）
 */
int aov_pipeline_init(const AOV_CONFIG_S *cfg);

/* Deferred until recorder/AI/RTSP are ready, with input gated. */
int aov_pipeline_start_venc(void);
/* Rebuild online VPSS jobs at a mode boundary; all workers must be paused. */
int aov_pipeline_set_vpss_running(int running);

/**
 * @brief 销毁 pipeline；初始化失败时也必须调用，仅释放已取得的资源。
 */
void aov_pipeline_deinit(void);

/**
 * @brief 获取 VENC 通道 fd（用于 poll/select 等待帧就绪）
 */
int aov_pipeline_get_venc_fd(void);

/**
 * @brief 获取 VENC 编码码流
 * @param stream 输出码流结构
 * @param timeout_ms 超时时间 (ms)
 * @return 0 成功，非 0 失败
 */
int aov_pipeline_get_venc_stream(VENC_STREAM_S *stream, int timeout_ms);

/**
 * @brief 释放 VENC 编码码流
 */
int aov_pipeline_release_venc_stream(VENC_STREAM_S *stream);

/**
 * @brief 从 VPSS 子通道获取 RGB planar 帧（用于 AI 检测）
 * @param frame 输出帧结构
 * @param timeout_ms 超时时间 (ms)
 * @return 0 成功，非 0 失败
 */
int aov_pipeline_get_detect_frame(VIDEO_FRAME_INFO_S *frame, int timeout_ms);

/**
 * @brief 释放检测帧
 */
int aov_pipeline_release_detect_frame(VIDEO_FRAME_INFO_S *frame);

/**
 * @brief 请求 I 帧
 */
int aov_pipeline_request_idr(void);

/**
 * @brief 设置 AOV 模式
 * @param enable 1=AOV 模式（单帧），0=常规模式
 */
int aov_pipeline_set_aov_mode(int enable);

#ifdef __cplusplus
}
#endif

#endif /* __AOV_PIPELINE_H__ */
