#ifndef __AOV_CONFIG_H__
#define __AOV_CONFIG_H__

#include <stddef.h>

/*
 * 调试开关：
 *   1 = 不休眠、持续 HIGH FPS 出流（先验证多媒体链路：sensor→ISP→VPSS→VENC→RTSP/录像）
 *   0 = 正常 AOV 休眠/唤醒逻辑（多媒体验证通过后切回）
 */
#define AOV_DEBUG_NO_SUSPEND 0

/* RTSP 暂不接入；后续参考 ipcamera_aov 实现后再启用。 */
#define AOV_ENABLE_RTSP 0

/* LOW cycle summary cadence at info log level; debug still prints every cycle. */
#define AOV_LOW_SUMMARY_INTERVAL 5

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief AOV Demo 集中配置结构体
 * 所有可调参数统一管理，后续可扩展为 ini 配置文件解析
 */
typedef struct {
    /* Sensor */
    int         sensor_type;         /* sensor 型号枚举 */
    int         main_width;          /* 主码流宽度 */
    int         main_height;         /* 主码流高度 */
    int         sub_width;           /* 子码流宽度（AI 检测输入）*/
    int         sub_height;          /* 子码流高度（AI 检测输入）*/

    /* VENC */
    int         high_fps;            /* 高帧率模式帧率 */
    int         bitrate_kbps;        /* 编码码率 (kbps) */

    /* AOV 时序 */
    int         wakeup_interval_ms;  /* WDT LOW周期；TIMER续计，HIGH暂停，LOW首轮重启 */
    int         no_target_timeout_ms;/* 高帧率模式下无目标超时 (ms) */
    int         startup_no_target_frames; /* 启动后连续有效无人检测帧数，0=直接 LOW */
    int         button_debounce_ms;  /* BUTTON1 醒着时的软件去抖；RTC使用下降沿 */

    /* AI 检测 */
    const char *model_path;          /* PD 模型文件路径 */
    float       detect_threshold;    /* 检测置信度阈值 */

    /* 录像 */
    const char *record_path;         /* SD 卡录像存储目录 */
    int         record_segment_seconds; /* 0=不按时长切段；>0 到时等下个 IDR */
    int         record_segment_mb;      /* 文件大小软上限，等待 IDR */
    int         record_sync_ms;         /* HIGH 的持久化周期 */
    int         record_low_batch_frames; /* LOW 内存攒帧数，达到后同步；受8MiB上限约束 */
    int         record_time_lapse;      /* LOW 缩时回放；0=真实时间 */

    /* 主码流 RGN OSD，AI 子通道不叠加 */
    int         osd_enable;
    int         osd_x;
    int         osd_y;

    /* RTSP */
    int         rtsp_port;           /* RTSP 服务端口 */

    /* GPIO (PIR 模拟) */
    int         pir_gpio_num;        /* PIR 电平业务事件，-1 禁用；不用于伪造硬件来源 */

} AOV_CONFIG_S;

/**
 * @brief 获取默认配置
 */
static inline AOV_CONFIG_S aov_config_get_default(void)
{
    AOV_CONFIG_S cfg = {
        .sensor_type         = 0,       /* 默认 sensor，具体枚举见 pipeline */
        .main_width          = 1920,
        .main_height         = 1080,
        .sub_width           = 448,
        .sub_height          = 256,

        .high_fps            = 30,
        .bitrate_kbps        = 2048,

        .wakeup_interval_ms  = 1000,    /* 默认 LOW 约1fps */
        .no_target_timeout_ms = 5000,
        .startup_no_target_frames = 300, /* 对齐 ipcamera_aov 启动条件 */
        .button_debounce_ms  = 20,

        .model_path          = NULL,    /* 由 sensor profile 决定，main 启动时填充 */
        .detect_threshold    = 0.6f,

        .record_path         = "/mnt/sd/aov_record/",
        .record_segment_seconds = 0,
        .record_segment_mb   = 40,
        .record_sync_ms      = 1000,
        .record_low_batch_frames = 30,
        .record_time_lapse   = 0,
        .osd_enable          = 1,
        .osd_x               = 16,
        .osd_y               = 16,

        .rtsp_port           = 8554,

        .pir_gpio_num        = -1,      /* TIMER + BUTTON1；PIR电平事件默认关闭 */
    };
    return cfg;
}

#ifdef __cplusplus
}
#endif

#endif /* __AOV_CONFIG_H__ */
