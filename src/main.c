#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <unistd.h>

#include "aov_config.h"
#include "aov_platform.h"
#include "aov_pipeline.h"
#include "aov_detect.h"
#include "aov_record.h"
#include "aov_rtsp.h"
#include "aov_sensor.h"
#include "aov_state.h"

#define AOV_LOG_TAG "AOV_MAIN"
#include "aov_log.h"

static volatile sig_atomic_t g_exit_flag = 0;

static void signal_handler(int sig)
{
    (void)sig;
    g_exit_flag = 1;
}

int main(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    /* 重定向到文件时也及时输出，保留 suspend 前后的诊断信息。 */
    setvbuf(stdout, NULL, _IOLBF, 0);
    aov_log_init_from_env();

    AOV_LOG("=== AOV Demo Application ===");

    /* 先解析 sensor profile，未知名称尽早失败；模型/PQ 路径随 profile 决定 */
    if (aov_sensor_select_profile() != 0) {
        AOV_ERR("sensor profile select failed");
        return -1;
    }
    AOV_LOG("Profile: %s | model: %s", aov_sensor_get_profile_name(),
            aov_sensor_get_model_path());
    AOV_LOG("log level: %s (AOV_LOG_LEVEL=error|warn|info|debug|trace)", aov_log_level_name());

    /* 注册信号处理 */
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);

    /* 1. 加载配置 */
    AOV_CONFIG_S cfg = aov_config_get_default();
    cfg.model_path = aov_sensor_get_model_path();
    AOV_LOG("config loaded: main=%dx%d, sub=%dx%d, fps=%d, wakeup=%dms",
            cfg.main_width, cfg.main_height,
            cfg.sub_width, cfg.sub_height,
            cfg.high_fps, cfg.wakeup_interval_ms);

    /* 2. 初始化平台（WDT、GPIO） */
    if (aov_platform_init(&cfg) != 0) {
        AOV_ERR("platform init failed");
        return -1;
    }

    /* 3. 初始化 pipeline（VI/VPSS/VENC） */
    if (aov_pipeline_init(&cfg) != 0) {
        AOV_ERR("pipeline init failed");
        goto err_pipeline;
    }

    /* 4. 初始化 AI 检测 */
    if (aov_detect_init(cfg.model_path, cfg.detect_threshold) != 0) {
        AOV_ERR("detect init failed");
        goto err_pipeline;
    }

    /* 5. 初始化录像 */
    if (aov_record_init(&cfg) != 0) {
        AOV_ERR("record init failed");
        goto err_detect;
    }

    /* 6. 初始化 RTSP（创建但不启动） */
#if AOV_ENABLE_RTSP
    if (aov_rtsp_init(cfg.rtsp_port) != 0) {
        AOV_ERR("rtsp init failed");
        goto err_record;
    }
#endif

    /* 7. 启动状态机 */
    if (aov_state_init(&cfg) != 0) {
        AOV_ERR("state init failed");
        goto err_record;
    }

    AOV_LOG("=== AOV Demo Started ===");
    AOV_LOG("  LOW: %dms WDT period; TIMER cycles preserve countdown", cfg.wakeup_interval_ms);
    AOV_LOG("  BUTTON1: wake/enter HIGH; release + %dms valid no-target returns LOW",
            cfg.no_target_timeout_ms);
    AOV_LOG("  Startup: %d consecutive no-target frames before LOW FPS", cfg.startup_no_target_frames);
    AOV_LOG("  High FPS: %d fps (event triggered)", cfg.high_fps);
    AOV_LOG("  VENC PTS / mode boundary clock: CLOCK_MONOTONIC_RAW");
#if AOV_ENABLE_RTSP
    AOV_LOG("  RTSP URL: rtsp://<board_ip>:%d/live0", cfg.rtsp_port);
#else
    AOV_LOG("  RTSP: disabled");
#endif
    AOV_LOG("  Record: %s", cfg.record_path);

    /* 阻塞运行 */
    while (!g_exit_flag && aov_state_is_running()) {
        usleep(500000);
    }

    /* 8. 清理退出 */
    int failed = !g_exit_flag;
    AOV_LOG("=== AOV Demo Shutting Down ===");

    aov_state_stop();
#if AOV_ENABLE_RTSP
    aov_rtsp_deinit();
#endif
    if (aov_record_close() != 0) failed = 1;
    aov_detect_deinit();
    aov_pipeline_deinit();
    aov_platform_deinit();

    AOV_LOG("=== AOV Demo Exited ===");
    return failed ? 1 : 0;

err_record:
#if AOV_ENABLE_RTSP
    aov_rtsp_deinit();
#endif
    aov_record_close();
err_detect:
    aov_detect_deinit();
err_pipeline:
    aov_pipeline_deinit();
    aov_platform_deinit();
    return -1;
}
