#ifndef __AOV_RTSP_H__
#define __AOV_RTSP_H__

#include "cvi_comm_venc.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 初始化 RTSP 模块（创建 context 和 session，但不启动服务）
 * @param port RTSP 服务端口
 * @return 0 成功，-1 失败
 */
int aov_rtsp_init(int port);

/**
 * @brief 反初始化 RTSP 模块
 */
void aov_rtsp_deinit(void);

/**
 * @brief 启动 RTSP 服务（高帧率模式时调用）
 * @return 0 成功，-1 失败
 */
int aov_rtsp_start(void);

/**
 * @brief 停止 RTSP 服务（切低功耗时调用）
 */
void aov_rtsp_stop(void);

/**
 * @brief 发送一帧编码码流到 RTSP
 * @param stream VENC 输出的码流
 * @return 0 成功，-1 失败
 */
int aov_rtsp_send_frame(VENC_STREAM_S *stream);

/**
 * @brief RTSP 服务是否正在运行
 */
int aov_rtsp_is_running(void);

#ifdef __cplusplus
}
#endif

#endif /* __AOV_RTSP_H__ */
