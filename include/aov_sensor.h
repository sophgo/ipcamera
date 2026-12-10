#ifndef __AOV_SENSOR_H__
#define __AOV_SENSOR_H__

#include <sensor_cfg.h>
#include "aov_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 初始化 sensor（配置 + MIPI 上电 + probe）
 *
 * 流程严格参照 ipcamera_aov 板端验证过的 app_ipcam_vi.c:
 *   CVI_SNS_GetConfigInfo -> CVI_SNS_SetSnsDrvCfg
 *   -> MIPI reset/clk 上电时序 -> CVI_SNS_SetSnsProbe
 *
 * 默认使用 cv184-cv2003 profile。可通过 AOV_SENSOR_PROFILE 切换：
 *   cv184-cv2003: CV2003 1L MIPI 1080p30 10bit, bus 2, i2c 0x35
 *   cv190-sc2331: SC2331 1L MIPI 1080p30 10bit, bus 0, i2c 0x30
 *
 * @return 0 成功，非 0 失败
 */
int aov_sensor_init(void);

/**
 * @brief 解析并缓存 AOV_SENSOR_PROFILE 选择（可在 main 早期调用以尽早失败）
 *
 * aov_sensor_init 内部会复用该结果；重复调用安全。
 *
 * @return 0 成功，非 0 为未知 profile 名
 */
int aov_sensor_select_profile(void);

/**
 * @brief 获取 sensor 配置（供 pipeline 填 VI dev/ISP 属性）
 * @return SENSOR_CFG_S 指针（aov_sensor_init 后有效）
 */
const SENSOR_CFG_S *aov_sensor_get_cfg(void);

const char *aov_sensor_get_profile_name(void);

/* 以下 getter 在 aov_sensor_select_profile() 成功后有效 */
const char *aov_sensor_get_model_path(void);  /* 平台对应 PD 模型路径 */
const char *aov_sensor_get_pq_path(void);     /* ISP PQ bin 路径 */
int aov_sensor_pq_required(void);             /* 1=PQ 缺失/失败视为启动失败 */

#ifdef __cplusplus
}
#endif

#endif /* __AOV_SENSOR_H__ */
