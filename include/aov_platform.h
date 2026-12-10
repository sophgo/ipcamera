#ifndef __AOV_PLATFORM_H__
#define __AOV_PLATFORM_H__

#include "aov_config.h"
#include "aov_wakeup.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AOV_SUSPEND_BUTTON_PENDING 1 /* Still awake; consume event or await release. */

typedef struct {
    unsigned long cycle;
    long long wake_ms;
    long long get_ai_ms;
    long long ai_ms;
    long long release_ai_ms;
    long long get_venc_ms;
    long long record_ms;
    long long release_venc_ms;
    long long request_idr_ms;
} aov_low_profile_s;

/**
 * @brief 初始化平台功耗管理（WDT、BUTTON1及可选PIR电平事件）
 */
int aov_platform_init(const AOV_CONFIG_S *cfg);

/**
 * @brief 反初始化平台
 */
void aov_platform_deinit(void);

/**
 * @brief 系统挂起至内存（Suspend to RAM）
 * @return 0 成功，1 按键待处理/未松开（尚未STR），-1 失败
 * STR前刷新控制台输出；debug日志级别才等待UART物理发送排空。
 */
int aov_platform_suspend(void);
void aov_platform_set_low_profile(const aov_low_profile_s *profile);
/* Stop the LOW timer before HIGH work; next LOW STR starts a new period. */
void aov_platform_pause_wdt(void);

/**
 * @brief 一次性取出最近一次成功STR的锁存值；1=有记录，0=已消费，-1=参数错误
 */
int aov_platform_take_wakeup(aov_wakeup_info_s *info);
/* Awake button business events are separate from hardware wake records. */
int aov_platform_take_button_event(void);
int aov_platform_button_is_pressed(void);

/**
 * @brief 读取 GPIO 值
 * @param gpio_num GPIO 编号
 * @return 0 或 1，失败返回 -1
 */
int aov_platform_gpio_read(int gpio_num);

/**
 * @brief 写入 GPIO 值
 * @param gpio_num GPIO 编号
 * @param value 0 或 1
 * @return 0 成功，-1 失败
 */
int aov_platform_gpio_write(int gpio_num, int value);

#ifdef __cplusplus
}
#endif

#endif /* __AOV_PLATFORM_H__ */
