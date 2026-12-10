#ifndef __AOV_STATE_H__
#define __AOV_STATE_H__

#include "aov_config.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    AOV_STATE_LOW_FPS = 0,   /* 低功耗循环模式 */
    AOV_STATE_HIGH_FPS,      /* 高帧率出流模式 */
} aov_state_e;

/**
 * @brief 初始化状态机（创建四个工作线程）
 * @param cfg 全局配置
 * @return 0 成功，-1 失败
 */
int aov_state_init(const AOV_CONFIG_S *cfg);

/**
 * @brief 运行状态机（阻塞直到收到退出信号）
 */
void aov_state_run(void);

/**
 * @brief 停止状态机（通知所有线程退出）
 */
void aov_state_stop(void);

/**
 * @brief 获取当前状态
 */
aov_state_e aov_state_get(void);

int aov_state_is_running(void);

#ifdef __cplusplus
}
#endif

#endif /* __AOV_STATE_H__ */
