#ifndef __AOV_DETECT_H__
#define __AOV_DETECT_H__

#include "cvi_comm_video.h"
#include <stdint.h>

#define AOV_DETECT_MAX_BOXES 16

typedef struct {
    float x1, y1, x2, y2;
    float score;
} aov_detect_box_s;

/* Owned snapshot; coordinates refer to the AI input image, before scaling
 * to the main stream. All SDK metadata can be released after this copy. */
typedef struct {
    int person_count;
    unsigned int box_count;
    unsigned int width, height;
    aov_detect_box_s boxes[AOV_DETECT_MAX_BOXES];
} aov_detect_result_s;

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 初始化 AI 检测（加载 PD 模型）
 * @param model_path 模型文件路径
 * @param threshold 检测置信度阈值
 * @return 0 成功，-1 失败
 */
int aov_detect_init(const char *model_path, float threshold);

/**
 * @brief 反初始化 AI 检测
 */
void aov_detect_deinit(void);

/**
 * @brief 执行人形检测推理
 * @param frame VPSS 输出的 RGB planar 帧
 * @param result 输出人数和检测框的自有副本
 * @return 0 成功，-1 失败
 */
int aov_detect_run(VIDEO_FRAME_INFO_S *frame, aov_detect_result_s *result);

#ifdef __cplusplus
}
#endif

#endif /* __AOV_DETECT_H__ */
