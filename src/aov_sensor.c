#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "aov_sensor.h"
#include "cvi_sensor.h"
#include "cvi_mipi.h"

#define AOV_LOG_TAG "AOV_SENSOR"
#include "aov_log.h"

typedef struct {
    const char *name;
    const char *sensor_name;
    int sns_type;
    int bus_id;
    int i2c_addr;
    int mipi_dev;
    short lane_id[5];
    char pn_swap[5];
    int mclk;
    const char *model_path;  /* 平台对应的 PD 模型（184=bmodel, 190=cvimodel） */
    const char *pq_path;     /* ISP PQ bin 路径 */
    int pq_required;         /* 1=缺失/加载失败视为启动失败；0=可选，失败仅告警 */
} aov_sensor_profile_t;

static const aov_sensor_profile_t g_sensor_profiles[] = {
    {
        .name = "cv184-cv2003",
        .sensor_name = "CV2003",
        .sns_type = CVSENS_CV2003_1L_MIPI_2M_1080P_30FPS_10BIT,
        .bus_id = 2,
        .i2c_addr = 0x35,
        .mipi_dev = 0,
        .lane_id = {1, 2, -1, -1, -1},
        .pn_swap = {1, 1, 0, 0, 0},
        .mclk = 1,
        .model_path = "/mnt/sd/yolov8n_det_monitor_person_256_448_INT8_cv184x.bmodel",
        .pq_path = "/mnt/sd/aov_v1.1.bin",
        .pq_required = 1,    /* 原 184 行为不变：PQ 加载失败即启动失败 */
    },
    {
        .name = "cv190-sc2331",
        .sensor_name = "SC2331",
        .sns_type = SMS_SC2331_1L_MIPI_2M_30FPS_10BIT,
        .bus_id = 0,
        .i2c_addr = 0x30,
        .mipi_dev = 0,
        .lane_id = {0, 1, -1, -1, -1},
        .pn_swap = {1, 1, 0, 0, 0},
        .mclk = 0,
        .model_path = "/mnt/sd/yolov8n_det_monitor_person_256_448_INT8_cv190x.cvimodel",
        .pq_path = "/mnt/sd/aov_cv190_sc2331.bin",
        .pq_required = 0,    /* SC2331 暂无调优 PQ：缺失/失败仅告警，用驱动默认参数 */
    },
};

static const aov_sensor_profile_t *g_active_profile = &g_sensor_profiles[0];

static const aov_sensor_profile_t *select_sensor_profile(void)
{
    const char *name = getenv("AOV_SENSOR_PROFILE");
    if (!name || !*name) name = getenv("AOV_BOARD_PROFILE");
    if (!name || !*name || strcmp(name, "cv184") == 0 || strcmp(name, "cv2003") == 0)
        return &g_sensor_profiles[0];
    if (strcmp(name, "cv190") == 0 || strcmp(name, "sc2331") == 0)
        return &g_sensor_profiles[1];

    for (size_t i = 0; i < sizeof(g_sensor_profiles) / sizeof(g_sensor_profiles[0]); ++i) {
        if (strcmp(name, g_sensor_profiles[i].name) == 0 ||
            strcmp(name, g_sensor_profiles[i].sensor_name) == 0)
            return &g_sensor_profiles[i];
    }

    AOV_ERR("unknown AOV_SENSOR_PROFILE=%s; use cv184-cv2003 or cv190-sc2331", name);
    return NULL;
}

/* sensor 配置来自板级 profile；默认保持 cv1842cp WEvB + CV2003。 */
static SENSOR_CFG_S g_sensor_cfg;

int aov_sensor_select_profile(void)
{
    const aov_sensor_profile_t *profile = select_sensor_profile();
    if (!profile) {
        g_active_profile = NULL;
        return -1;
    }
    g_active_profile = profile;
    return 0;
}

int aov_sensor_init(void)
{
    CVI_S32 ret;
    SNS_COMBO_DEV_ATTR_S combo_attr;
    SNS_INI_CFG_S *ini = &g_sensor_cfg.sns_ini_cfg;

    memset(&g_sensor_cfg, 0, sizeof(g_sensor_cfg));
    if (aov_sensor_select_profile() != 0) return -1;

    /* ---- 1. 填充 sensor ini 配置（对照 ipcamera 的 paramparse 从 ini 读的字段） ---- */
    ini->devNum = 1;
    ini->enSnsMode = 0;
    ini->enSnsType[0] = g_active_profile->sns_type;
    ini->s32BusId[0] = g_active_profile->bus_id;
    ini->s32SnsI2cAddr[0] = g_active_profile->i2c_addr;
    ini->MipiDev[0] = g_active_profile->mipi_dev;
    for (int j = 0; j < 5; ++j) {
        ini->as16LaneId[0][j] = g_active_profile->lane_id[j];
        ini->as8PNSwap[0][j] = g_active_profile->pn_swap[j];
    }
    ini->u8HwSync[0] = 0;
    ini->stMclkAttr[0].bMclkEn = 1;
    ini->stMclkAttr[0].u8Mclk = g_active_profile->mclk;
    ini->s32RstPort[0] = 0;                                        /* ini 未配置，ipcamera 同样用默认 0 */
    ini->s32RstPin[0] = 0;
    ini->s32RstPol[0] = 0;
    for (int j = 0; j < SWITCH_GPIO_NUM; j++) {
        ini->s32SwitchPort[0][j] = -1;
        ini->s32SwitchPin[0][j] = -1;
        ini->s32SwitchPol[0][j] = -1;
    }

    /* ---- 2. 按 sensor 型号查表获取配置（宽高/格式/bayer/帧率等） ---- */
    ret = CVI_SNS_GetConfigInfo(&g_sensor_cfg);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_SNS_GetConfigInfo failed: 0x%x", ret);
        return -1;
    }

    ret = CVI_SNS_SetSnsDrvCfg(&g_sensor_cfg);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_SNS_SetSnsDrvCfg failed: 0x%x", ret);
        return -1;
    }

    /* ---- 3. MIPI/sensor 上电时序（对照 app_ipcam_Vi_Mipi_Start） ---- */
    ret = CVI_MIPI_SetSensorReset(ini->MipiDev[0], ini->s32RstPort[0],
                                  ini->s32RstPin[0], ini->s32RstPol[0], 1);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_MIPI_SetSensorReset(assert) failed: 0x%x", ret);
        return -1;
    }

    ret = CVI_MIPI_SetMipiReset(0, 1);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_MIPI_SetMipiReset failed: 0x%x", ret);
        return -1;
    }

    if (CVI_SNS_GetSnsRxAttr(0, &combo_attr) != CVI_SUCCESS) {
        AOV_ERR("CVI_SNS_GetSnsRxAttr failed");
        return -1;
    }
    if (combo_attr.input_mode == INPUT_MODE_MIPI ||
        combo_attr.input_mode == INPUT_MODE_SUBLVDS ||
        combo_attr.input_mode == INPUT_MODE_HISPI) {
        combo_attr.cif_mode = ini->enSnsMode;
    }

    ret = CVI_MIPI_SetMipiAttr(0, (CVI_VOID *)&combo_attr);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_MIPI_SetMipiAttr failed: 0x%x", ret);
        return -1;
    }

    ret = CVI_MIPI_SetSensorClock(ini->MipiDev[0], 1);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_MIPI_SetSensorClock failed: 0x%x", ret);
        return -1;
    }

    usleep(20);

    ret = CVI_MIPI_SetSensorReset(ini->MipiDev[0], ini->s32RstPort[0],
                                  ini->s32RstPin[0], ini->s32RstPol[0], 0);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_MIPI_SetSensorReset(deassert) failed: 0x%x", ret);
        return -1;
    }

    if (CVI_SNS_SetSnsProbe(0) != CVI_SUCCESS) {
        AOV_ERR("CVI_SNS_SetSnsProbe failed");
        return -1;
    }

    AOV_LOG("sensor %s profile=%s init done: %dx%d %.1ffps bayer=%d wdr=%d "
            "bus=%d i2c=0x%x mipi=%d mclk=%d lane={%d,%d,%d,%d,%d} swap={%d,%d,%d,%d,%d}",
            g_active_profile->sensor_name,
            g_active_profile->name,
            g_sensor_cfg.sns_cfg.u32ImageWigth[0],
            g_sensor_cfg.sns_cfg.u32ImageHeight[0],
            g_sensor_cfg.sns_cfg.f32FrameRate[0],
            g_sensor_cfg.sns_cfg.enBayerFormat[0],
            g_sensor_cfg.sns_cfg.enWDRMode[0],
            ini->s32BusId[0], ini->s32SnsI2cAddr[0], ini->MipiDev[0],
            ini->stMclkAttr[0].u8Mclk,
            ini->as16LaneId[0][0], ini->as16LaneId[0][1], ini->as16LaneId[0][2],
            ini->as16LaneId[0][3], ini->as16LaneId[0][4],
            ini->as8PNSwap[0][0], ini->as8PNSwap[0][1], ini->as8PNSwap[0][2],
            ini->as8PNSwap[0][3], ini->as8PNSwap[0][4]);
    return 0;
}

const SENSOR_CFG_S *aov_sensor_get_cfg(void)
{
    return &g_sensor_cfg;
}

const char *aov_sensor_get_profile_name(void)
{
    return g_active_profile ? g_active_profile->name : "unknown";
}

const char *aov_sensor_get_model_path(void)
{
    return g_active_profile ? g_active_profile->model_path : NULL;
}

const char *aov_sensor_get_pq_path(void)
{
    return g_active_profile ? g_active_profile->pq_path : NULL;
}

int aov_sensor_pq_required(void)
{
    return g_active_profile ? g_active_profile->pq_required : 1;
}
