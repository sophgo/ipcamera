#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <poll.h>
#include <pthread.h>
#include <errno.h>
#include <stdint.h>

#include "aov_pipeline.h"
#include "aov_sensor.h"
#include "aov_osd.h"
#include "cvi_sys.h"
#include "cvi_vb.h"
#include "cvi_buffer.h"
#include "cvi_vi.h"
#include "cvi_vpss.h"
#include "cvi_venc.h"
#include "cvi_isp.h"
#include "cvi_ae.h"
#include "cvi_awb.h"
#include "cvi_bin.h"
#include "cvi_sensor.h"

/* AOV 模式 PQ 参数文件路径随 sensor profile 决定（aov_sensor_get_pq_path） */

#define AOV_LOG_TAG "AOV_PIPELINE"
#include "aov_log.h"

/* 内部常量 */
#define VENC_CHN_MAIN       0
#define VPSS_GRP_MAIN       0
#define VPSS_CHN_MAIN       0   /* 主码流 → VENC */
#define VPSS_CHN_SUB        1   /* 子码流 → AI 检测 */
#define VI_DEV_ID           0
#define VI_PIPE_ID          0
#define VI_CHN_ID           0

static int g_venc_fd = -1;
static int g_venc_started;
static int g_vpss_running;
/* Track ownership immediately, including partially initialized modules. */
static int g_sys_ready, g_vb_ready, g_vi_dev_ready, g_vi_pipe_ready;
static int g_vi_pipe_started, g_vi_chn_ready;
static int g_ae_ready, g_awb_ready, g_isp_ready, g_isp_thread_started;
static pthread_t g_isp_thread;
static int g_vpss_ready, g_vpss_main_ready, g_vpss_sub_ready;
static int g_bound, g_venc_ready;

/**
 * @brief 初始化 VB 缓存池
 */
static int pipeline_vb_init(const AOV_CONFIG_S *cfg)
{
    VB_CONFIG_S vb_cfg;
    memset(&vb_cfg, 0, sizeof(VB_CONFIG_S));

    /* VB 池只有一个：AI 检测子码流（VPSS CHN1 输出 RGB888）。
     * VI 内部 offline 所需内存由驱动自管；VI chn→VPSS 硬件直连；
     * VPSS→VENC 走 SBM 行缓冲——主码流链路均不占 VB */
    vb_cfg.astCommPool[0].u32BlkSize =
        COMMON_GetPicBufferSize(cfg->sub_width, cfg->sub_height,
                                PIXEL_FORMAT_RGB_888_PLANAR, DATA_BITWIDTH_8,
                                COMPRESS_MODE_NONE, DEFAULT_ALIGN);
    vb_cfg.astCommPool[0].u32BlkCnt = 4;
    vb_cfg.astCommPool[0].enRemapMode = VB_REMAP_MODE_CACHED;

    vb_cfg.u32MaxPoolCnt = 1;

    CVI_S32 ret = CVI_VB_SetConfig(&vb_cfg);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_VB_SetConfig failed: 0x%x", ret);
        return -1;
    }

    ret = CVI_VB_Init();
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_VB_Init failed: 0x%x", ret);
        return -1;
    }

    g_vb_ready = 1;
    AOV_LOG("VB init done (main: %dx%d, sub: %dx%d)",
            cfg->main_width, cfg->main_height, cfg->sub_width, cfg->sub_height);
    return 0;
}

/**
 * @brief 初始化 VI
 */
static int pipeline_vi_init(const AOV_CONFIG_S *cfg)
{
    /* VI 设备属性：从 sensor 查表结果填充（对照 ipcamera app_ipcam_Vi_Dev_Start） */
    const SENSOR_CFG_S *sns = aov_sensor_get_cfg();
    const SNS_CFG_S *sns_cfg = &sns->sns_cfg;

    VI_DEV_ATTR_S dev_attr;
    memset(&dev_attr, 0, sizeof(VI_DEV_ATTR_S));
    dev_attr.snrFps = sns_cfg->f32FrameRate[0];
    dev_attr.stSize.u32Width = sns_cfg->u32ImageWigth[0];
    dev_attr.stSize.u32Height = sns_cfg->u32ImageHeight[0];
    dev_attr.enBayerFormat = sns_cfg->enBayerFormat[0];
    dev_attr.enIntfMode = (VI_INTF_MODE_E)sns_cfg->enInterFaceMode[0];
    dev_attr.enInputDataType = (VI_DATA_TYPE_E)sns_cfg->enFormatMode[0];
    dev_attr.enDataSeq = (VI_YUV_DATA_SEQ_E)sns_cfg->enYuvFormat[0];
    dev_attr.stWDRAttr.enWDRMode = sns_cfg->enWDRMode[0];
    dev_attr.enWorkMode = (VI_WORK_MODE_E)sns_cfg->enChnMode[0];
    dev_attr.enScanMode = VI_SCAN_PROGRESSIVE;

    /* VI Dev 绑定 Pipe：必须先绑定才能 EnableDev（驱动检查 num==0 会报 INVALID_PARA） */
    VI_DEV_BIND_PIPE_S bind_attr;
    memset(&bind_attr, 0, sizeof(bind_attr));
    bind_attr.u32Num = 1;
    bind_attr.MipiDev = 0;
    bind_attr.PipeId[0] = VI_PIPE_ID;

    CVI_S32 ret = CVI_VI_SetDevBindAttr(VI_DEV_ID, &bind_attr);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_VI_SetDevBindAttr failed: 0x%x", ret);
        return -1;
    }

    ret = CVI_VI_SetDevAttr(VI_DEV_ID, &dev_attr);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_VI_SetDevAttr failed: 0x%x", ret);
        return -1;
    }

    ret = CVI_VI_EnableDev(VI_DEV_ID);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_VI_EnableDev failed: 0x%x", ret);
        return -1;
    }

    g_vi_dev_ready = 1;
    /* VI Pipe（字段对齐 ipcamera：bit width 和 frame rate 必须设置，否则 ISP DMA 尺寸计算异常） */
    VI_PIPE_ATTR_S pipe_attr;
    memset(&pipe_attr, 0, sizeof(VI_PIPE_ATTR_S));
    pipe_attr.enPipeBypassMode = VI_PIPE_BYPASS_NONE;
    pipe_attr.bYuvSkip = CVI_FALSE;
    pipe_attr.u32MaxW = cfg->main_width;
    pipe_attr.u32MaxH = cfg->main_height;
    pipe_attr.enPixFmt = PIXEL_FORMAT_RGB_BAYER_12BPP;
    pipe_attr.enBitWidth = DATA_BITWIDTH_12;
    pipe_attr.stFrameRate.s32SrcFrameRate = -1;
    pipe_attr.stFrameRate.s32DstFrameRate = -1;
    pipe_attr.enCompressMode = COMPRESS_MODE_NONE;

    ret = CVI_VI_CreatePipe(VI_PIPE_ID, &pipe_attr);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_VI_CreatePipe failed: 0x%x", ret);
        return -1;
    }

    g_vi_pipe_ready = 1;
    ret = CVI_VI_StartPipe(VI_PIPE_ID);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_VI_StartPipe failed: 0x%x", ret);
        return -1;
    }

    g_vi_pipe_started = 1;
    AOV_LOG("VI dev/pipe init done");
    return 0;
}

/**
 * @brief 初始化 VI Channel（对照 ini vi_cfg_chn0）
 * VI_OFFLINE_VPSS_ONLINE：VI 内部 offline，VPSS 从 ISP 硬件直取
 */
static int pipeline_vi_chn_init(const AOV_CONFIG_S *cfg)
{
    /* VI Channel */
    VI_CHN_ATTR_S chn_attr;
    memset(&chn_attr, 0, sizeof(VI_CHN_ATTR_S));
    chn_attr.stSize.u32Width = cfg->main_width;
    chn_attr.stSize.u32Height = cfg->main_height;
    chn_attr.enPixelFormat = PIXEL_FORMAT_NV12;
    chn_attr.enDynamicRange = DYNAMIC_RANGE_SDR8;
    chn_attr.enVideoFormat = VIDEO_FORMAT_LINEAR;
    chn_attr.enCompressMode = COMPRESS_MODE_TILE; /* 对照 ini vi_cfg_chn0 compress_mode=TILE */

    CVI_S32 ret = CVI_VI_SetChnAttr(VI_PIPE_ID, VI_CHN_ID, &chn_attr);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_VI_SetChnAttr failed: 0x%x", ret);
        return -1;
    }

    ret = CVI_VI_EnableChn(VI_PIPE_ID, VI_CHN_ID);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_VI_EnableChn failed: 0x%x", ret);
        return -1;
    }

    g_vi_chn_ready = 1;
    AOV_LOG("VI chn init done");
    return 0;
}

/**
 * @brief ISP 运行线程（CVI_ISP_Run 阻塞，对照 ipcamera ISP_Thread）
 */
static void *pipeline_isp_thread(void *arg)
{
    (void)arg;
    AOV_LOG("ISP thread running...");
    CVI_S32 ret = CVI_ISP_Run(VI_PIPE_ID);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_ISP_Run failed: 0x%x", ret);
    }
    return NULL;
}

/**
 * @brief 初始化 ISP（对照 ipcamera app_ipcam_Vi_Isp_Init）
 */
static int pipeline_isp_init(const AOV_CONFIG_S *cfg)
{
    CVI_S32 ret;
    const SENSOR_CFG_S *sns = aov_sensor_get_cfg();
    const SNS_CFG_S *sns_cfg = &sns->sns_cfg;

    /* 注册 AE/AWB 算法库 */
    ALG_LIB_S stAeLib;
    memset(&stAeLib, 0, sizeof(stAeLib));
    stAeLib.s32Id = VI_PIPE_ID;
    snprintf(stAeLib.acLibName, sizeof(stAeLib.acLibName), "%s", CVI_AE_LIB_NAME);
    ret = CVI_AE_Register(VI_PIPE_ID, &stAeLib);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_AE_Register failed: 0x%x", ret);
        return -1;
    }

    g_ae_ready = 1;
    ALG_LIB_S stAwbLib;
    memset(&stAwbLib, 0, sizeof(stAwbLib));
    stAwbLib.s32Id = VI_PIPE_ID;
    snprintf(stAwbLib.acLibName, sizeof(stAwbLib.acLibName), "%s", CVI_AWB_LIB_NAME);
    ret = CVI_AWB_Register(VI_PIPE_ID, &stAwbLib);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_AWB_Register failed: 0x%x", ret);
        return -1;
    }

    g_awb_ready = 1;
    /* ISP 绑定算法 */
    ISP_BIND_ATTR_S stBindAttr;
    memset(&stBindAttr, 0, sizeof(stBindAttr));
    stBindAttr.sensorId = 0;
    snprintf(stBindAttr.stAeLib.acLibName, sizeof(stBindAttr.stAeLib.acLibName), "%s", CVI_AE_LIB_NAME);
    stBindAttr.stAeLib.s32Id = VI_PIPE_ID;
    snprintf(stBindAttr.stAwbLib.acLibName, sizeof(stBindAttr.stAwbLib.acLibName), "%s", CVI_AWB_LIB_NAME);
    stBindAttr.stAwbLib.s32Id = VI_PIPE_ID;
    ret = CVI_ISP_SetBindAttr(VI_PIPE_ID, &stBindAttr);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_ISP_SetBindAttr failed: 0x%x", ret);
        return -1;
    }

    ret = CVI_ISP_MemInit(VI_PIPE_ID);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_ISP_MemInit failed: 0x%x", ret);
        return -1;
    }

    g_isp_ready = 1;
    /* ISP 公共属性 */
    ISP_PUB_ATTR_S stPubAttr;
    memset(&stPubAttr, 0, sizeof(stPubAttr));
    stPubAttr.enBayer = (ISP_BAYER_FORMAT_E)sns_cfg->enBayerFormat[0];
    stPubAttr.stWndRect.s32X = 0;
    stPubAttr.stWndRect.s32Y = 0;
    stPubAttr.stWndRect.u32Width = sns_cfg->u32ImageWigth[0];
    stPubAttr.stWndRect.u32Height = sns_cfg->u32ImageHeight[0];
    stPubAttr.stSnsSize.u32Width = sns_cfg->u32ImageWigth[0];
    stPubAttr.stSnsSize.u32Height = sns_cfg->u32ImageHeight[0];
    stPubAttr.f32FrameRate = sns_cfg->f32FrameRate[0];
    stPubAttr.enWDRMode = sns_cfg->enWDRMode[0];

    ret = CVI_ISP_SetPubAttr(VI_PIPE_ID, &stPubAttr);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_ISP_SetPubAttr failed: 0x%x", ret);
        return -1;
    }

    /* 统计信息配置（AE/AWB/AF 工作必需，对照 ipcamera） */
    ISP_STATISTICS_CFG_S stsCfg;
    memset(&stsCfg, 0, sizeof(stsCfg));
    ret = CVI_ISP_GetStatisticsConfig(VI_PIPE_ID, &stsCfg);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_ISP_GetStatisticsConfig failed: 0x%x", ret);
        return -1;
    }
    stsCfg.stAECfg.stCrop[0].bEnable = 0;
    stsCfg.stAECfg.stCrop[0].u16X = 0;
    stsCfg.stAECfg.stCrop[0].u16Y = 0;
    stsCfg.stAECfg.stCrop[0].u16W = stPubAttr.stWndRect.u32Width;
    stsCfg.stAECfg.stCrop[0].u16H = stPubAttr.stWndRect.u32Height;
    memset(stsCfg.stAECfg.au8Weight, 1,
           AE_WEIGHT_ZONE_ROW * AE_WEIGHT_ZONE_COLUMN * sizeof(CVI_U8));
    stsCfg.stWBCfg.u16ZoneRow = AWB_ZONE_ORIG_ROW;
    stsCfg.stWBCfg.u16ZoneCol = AWB_ZONE_ORIG_COLUMN;
    stsCfg.stWBCfg.stCrop.u16X = 0;
    stsCfg.stWBCfg.stCrop.u16Y = 0;
    stsCfg.stWBCfg.stCrop.u16W = stPubAttr.stWndRect.u32Width;
    stsCfg.stWBCfg.stCrop.u16H = stPubAttr.stWndRect.u32Height;
    stsCfg.stWBCfg.u16BlackLevel = 0;
    stsCfg.stWBCfg.u16WhiteLevel = 4095;
    stsCfg.stFocusCfg.stConfig.bEnable = 1;
    stsCfg.stFocusCfg.stConfig.u8HFltShift = 1;
    stsCfg.stFocusCfg.stConfig.s8HVFltLpCoeff[0] = 1;
    stsCfg.stFocusCfg.stConfig.s8HVFltLpCoeff[1] = 2;
    stsCfg.stFocusCfg.stConfig.s8HVFltLpCoeff[2] = 3;
    stsCfg.stFocusCfg.stConfig.s8HVFltLpCoeff[3] = 5;
    stsCfg.stFocusCfg.stConfig.s8HVFltLpCoeff[4] = 10;
    stsCfg.stFocusCfg.stConfig.stRawCfg.PreGammaEn = 0;
    stsCfg.stFocusCfg.stConfig.stPreFltCfg.PreFltEn = 1;
    stsCfg.stFocusCfg.stConfig.u16Hwnd = 17;
    stsCfg.stFocusCfg.stConfig.u16Vwnd = 15;
    stsCfg.stFocusCfg.stConfig.stCrop.bEnable = 0;
    stsCfg.stFocusCfg.stConfig.stCrop.u16X = AF_XOFFSET_MIN;
    stsCfg.stFocusCfg.stConfig.stCrop.u16Y = AF_YOFFSET_MIN;
    stsCfg.stFocusCfg.stConfig.stCrop.u16W = stPubAttr.stWndRect.u32Width - AF_XOFFSET_MIN * 2;
    stsCfg.stFocusCfg.stConfig.stCrop.u16H = stPubAttr.stWndRect.u32Height - AF_YOFFSET_MIN * 2;
    stsCfg.stFocusCfg.stHParam_FIR0.s8HFltHpCoeff[0] = 0;
    stsCfg.stFocusCfg.stHParam_FIR0.s8HFltHpCoeff[1] = 0;
    stsCfg.stFocusCfg.stHParam_FIR0.s8HFltHpCoeff[2] = 13;
    stsCfg.stFocusCfg.stHParam_FIR0.s8HFltHpCoeff[3] = 24;
    stsCfg.stFocusCfg.stHParam_FIR0.s8HFltHpCoeff[4] = 0;
    stsCfg.stFocusCfg.stHParam_FIR1.s8HFltHpCoeff[0] = 1;
    stsCfg.stFocusCfg.stHParam_FIR1.s8HFltHpCoeff[1] = 2;
    stsCfg.stFocusCfg.stHParam_FIR1.s8HFltHpCoeff[2] = 4;
    stsCfg.stFocusCfg.stHParam_FIR1.s8HFltHpCoeff[3] = 8;
    stsCfg.stFocusCfg.stHParam_FIR1.s8HFltHpCoeff[4] = 0;
    stsCfg.stFocusCfg.stVParam_FIR.s8VFltHpCoeff[0] = 13;
    stsCfg.stFocusCfg.stVParam_FIR.s8VFltHpCoeff[1] = 24;
    stsCfg.stFocusCfg.stVParam_FIR.s8VFltHpCoeff[2] = 0;
    stsCfg.unKey.bit1FEAeGloStat = 1;
    stsCfg.unKey.bit1FEAeLocStat = 1;
    stsCfg.unKey.bit1AwbStat1 = 1;
    stsCfg.unKey.bit1AwbStat2 = 1;
    stsCfg.unKey.bit1FEAfStat = 1;
    stsCfg.stFocusCfg.stConfig.u8ThLow = 0;
    stsCfg.stFocusCfg.stConfig.u8ThHigh = 255;
    stsCfg.stFocusCfg.stConfig.u8GainLow = 30;
    stsCfg.stFocusCfg.stConfig.u8GainHigh = 20;
    stsCfg.stFocusCfg.stConfig.u8SlopLow = 8;
    stsCfg.stFocusCfg.stConfig.u8SlopHigh = 15;

    ret = CVI_ISP_SetStatisticsConfig(VI_PIPE_ID, &stsCfg);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_ISP_SetStatisticsConfig failed: 0x%x", ret);
        return -1;
    }

    ret = CVI_ISP_Init(0);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_ISP_Init failed: 0x%x", ret);
        return -1;
    }

    AOV_LOG("ISP init done");
    (void)cfg;
    return 0;
}

/**
 * @brief 读取PQ文件并导入当前ISP；SetBinName只登记路径，不加载参数。
 */
static int pipeline_load_pq(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        AOV_ERR("open ISP PQ %s failed: %s", path, strerror(errno));
        return -1;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        AOV_ERR("seek ISP PQ %s failed: %s", path, strerror(errno));
        fclose(fp);
        return -1;
    }
    long size = ftell(fp);
    if (size < (long)sizeof(CVI_BIN_HEADER) || (uint64_t)size > UINT32_MAX ||
        fseek(fp, 0, SEEK_SET) != 0) {
        AOV_ERR("invalid/unreadable ISP PQ %s (size=%ld)", path, size);
        fclose(fp);
        return -1;
    }
    CVI_U8 *data = malloc((size_t)size);
    if (!data) {
        AOV_ERR("allocate ISP PQ buffer failed (%ld bytes)", size);
        fclose(fp);
        return -1;
    }
    size_t bytes = fread(data, 1, (size_t)size, fp);
    fclose(fp);
    if (bytes != (size_t)size) {
        AOV_ERR("read ISP PQ %s failed (%zu/%ld bytes)", path, bytes, size);
        free(data);
        return -1;
    }
    CVI_S32 ret = CVI_BIN_LoadParamFromBinEx(CVI_BIN_ID_ISP0, data, (CVI_U32)size);
    free(data);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("load ISP PQ %s failed: 0x%x", path, (unsigned int)ret);
        return -1;
    }
    AOV_LOG("ISP PQ loaded: %s (%ld bytes, ISP0)", path, size);
    return 0;
}

/**
 * @brief 启动 ISP 运行线程 + 帧率 + PQ 参数（对照 ipcamera app_ipcam_Vi_Isp_Start）
 */
static int pipeline_isp_start(void)
{
    CVI_S32 ret;

    /* ISP 运行线程 */
    ret = pthread_create(&g_isp_thread, NULL, pipeline_isp_thread, NULL);
    if (ret != 0) {
        AOV_ERR("create ISP thread failed: %d", ret);
        return -1;
    }

    g_isp_thread_started = 1;
    /* PQ已在ISP初始化后导入；这里登记工具使用的文件路径。 */
    const SENSOR_CFG_S *sns = aov_sensor_get_cfg();
    const char *pq_path = aov_sensor_get_pq_path();
    VI_DEV_ATTR_S dev_attr;
    memset(&dev_attr, 0, sizeof(dev_attr));
    ret = CVI_VI_GetDevAttr(VI_DEV_ID, &dev_attr);
    if (ret == CVI_SUCCESS && pq_path) {
        ret = CVI_BIN_SetBinName(dev_attr.stWDRAttr.enWDRMode, pq_path);
        if (ret != CVI_SUCCESS) {
            AOV_ERR("CVI_BIN_SetBinName %s failed: 0x%x", pq_path, (unsigned int)ret);
        }
    }

    /* 帧率设置（对照 ipcamera app_ipcam_Vi_framerate_Set） */
    ISP_PUB_ATTR_S pub_attr;
    memset(&pub_attr, 0, sizeof(pub_attr));
    ret = CVI_ISP_GetPubAttr(VI_PIPE_ID, &pub_attr);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_ISP_GetPubAttr failed: 0x%x", ret);
        return -1;
    }
    pub_attr.f32FrameRate = sns->sns_cfg.f32FrameRate[0];
    ret = CVI_ISP_SetPubAttr(VI_PIPE_ID, &pub_attr);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_ISP_SetPubAttr(framerate) failed: 0x%x", ret);
        return -1;
    }

    /* sensor 初始化（ISP 启动之后，对照 ipcamera Vi_Init） */
    if (CVI_SNS_SetSnsInit(0) != CVI_SUCCESS) {
        AOV_ERR("CVI_SNS_SetSnsInit failed");
        return -1;
    }

    AOV_LOG("ISP start done");
    return 0;
}

/**
 * @brief 初始化 VPSS
 */
static int pipeline_vpss_init(const AOV_CONFIG_S *cfg)
{
    /* VPSS 模式：DUAL（对照 ini [vpss_mode]，dev0=MEM、dev1=ISP） */
    VPSS_MODE_S vpss_mode;
    memset(&vpss_mode, 0, sizeof(vpss_mode));
    vpss_mode.enMode = VPSS_MODE_DUAL;
    vpss_mode.aenInput[0] = VPSS_INPUT_MEM;
    vpss_mode.aenInput[1] = VPSS_INPUT_ISP;
    CVI_S32 ret = CVI_VPSS_SetMode(&vpss_mode);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_VPSS_SetMode failed: 0x%x", ret);
        return -1;
    }

    /* VPSS Group（VI_OFFLINE_VPSS_ONLINE 模式：VPSS 从 ISP 硬件直取，对照 ini vpss_dev=1） */
    VPSS_GRP_ATTR_S grp_attr;
    memset(&grp_attr, 0, sizeof(VPSS_GRP_ATTR_S));
    grp_attr.stFrameRate.s32SrcFrameRate = -1;
    grp_attr.stFrameRate.s32DstFrameRate = -1;
    grp_attr.enPixelFormat = PIXEL_FORMAT_NV12;
    grp_attr.u32MaxW = cfg->main_width;
    grp_attr.u32MaxH = cfg->main_height;
    grp_attr.u8VpssDev = 1; /* VPSS_INPUT_ISP */

    ret = CVI_VPSS_CreateGrp(VPSS_GRP_MAIN, &grp_attr);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_VPSS_CreateGrp failed: 0x%x", ret);
        return -1;
    }

    g_vpss_ready = 1;
    /* VPSS 主码流通道（SBM 行缓冲直通 VENC，depth=0，省 1080p 整帧 VB） */
    VPSS_CHN_ATTR_S chn_attr;
    memset(&chn_attr, 0, sizeof(VPSS_CHN_ATTR_S));
    chn_attr.u32Width = cfg->main_width;
    chn_attr.u32Height = cfg->main_height;
    chn_attr.enVideoFormat = VIDEO_FORMAT_LINEAR;
    chn_attr.enPixelFormat = PIXEL_FORMAT_NV12;
    chn_attr.stFrameRate.s32SrcFrameRate = -1;
    chn_attr.stFrameRate.s32DstFrameRate = -1;
    chn_attr.bMirror = CVI_FALSE;
    chn_attr.bFlip = CVI_FALSE;
    chn_attr.u32Depth = 0;
    chn_attr.stNormalize.bEnable = CVI_FALSE;

    ret = CVI_VPSS_SetChnAttr(VPSS_GRP_MAIN, VPSS_CHN_MAIN, &chn_attr);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_VPSS_SetChnAttr CHN0 failed: 0x%x", ret);
        return -1;
    }

    /* SBM slice wrap buffer（对照 ini slice_config: grp0/chn0, line64）。
     * CV190X VENC/SBM path needs a deeper wrap queue than CV184X. */
    VPSS_CHN_BUF_WRAP_S buf_wrap;
    memset(&buf_wrap, 0, sizeof(buf_wrap));
    buf_wrap.bEnable = CVI_TRUE;
    buf_wrap.u32BufLine = 64;
    buf_wrap.u32WrapBufferSize =
        strcmp(aov_sensor_get_profile_name(), "cv190-sc2331") == 0 ? 10 : 5;
    ret = CVI_VPSS_SetChnBufWrapAttr(VPSS_GRP_MAIN, VPSS_CHN_MAIN, &buf_wrap);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_VPSS_SetChnBufWrapAttr CHN0 failed: 0x%x", ret);
        return -1;
    }
    AOV_LOG("VPSS CHN0 wrap enabled: line=%u size=%u",
            buf_wrap.u32BufLine, buf_wrap.u32WrapBufferSize);

    ret = CVI_VPSS_EnableChn(VPSS_GRP_MAIN, VPSS_CHN_MAIN);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_VPSS_EnableChn CHN0 failed: 0x%x", ret);
        return -1;
    }

    g_vpss_main_ready = 1;
    /* VPSS 子码流通道（AI 检测用，RGB888 直接喂 TDL，对照 ini chn1）*/
    memset(&chn_attr, 0, sizeof(VPSS_CHN_ATTR_S));
    chn_attr.u32Width = cfg->sub_width;
    chn_attr.u32Height = cfg->sub_height;
    chn_attr.enVideoFormat = VIDEO_FORMAT_LINEAR;
    chn_attr.enPixelFormat = PIXEL_FORMAT_RGB_888_PLANAR;
    chn_attr.stFrameRate.s32SrcFrameRate = -1;
    chn_attr.stFrameRate.s32DstFrameRate = -1;
    chn_attr.bMirror = CVI_FALSE;
    chn_attr.bFlip = CVI_FALSE;
    chn_attr.u32Depth = 1;
    chn_attr.stNormalize.bEnable = CVI_FALSE;

    ret = CVI_VPSS_SetChnAttr(VPSS_GRP_MAIN, VPSS_CHN_SUB, &chn_attr);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_VPSS_SetChnAttr CHN1 failed: 0x%x", ret);
        return -1;
    }

    ret = CVI_VPSS_EnableChn(VPSS_GRP_MAIN, VPSS_CHN_SUB);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_VPSS_EnableChn CHN1 failed: 0x%x", ret);
        return -1;
    }

    g_vpss_sub_ready = 1;
    /* Online jobs snapshot the canvas when StartGrp runs. Start only after
     * OSD, VENC and application services are ready, with VI input gated. */
    AOV_LOG("VPSS init done (CHN0: %dx%d, CHN1: %dx%d); capture deferred",
            cfg->main_width, cfg->main_height, cfg->sub_width, cfg->sub_height);
    return 0;
}

/**
 * @brief 初始化 VENC
 */
static int pipeline_venc_init(const AOV_CONFIG_S *cfg)
{
    VENC_CHN_ATTR_S chn_attr;
    memset(&chn_attr, 0, sizeof(VENC_CHN_ATTR_S));

    chn_attr.stVencAttr.enType = PT_H264;
    chn_attr.stVencAttr.u32MaxPicWidth = cfg->main_width;
    chn_attr.stVencAttr.u32MaxPicHeight = cfg->main_height;
    chn_attr.stVencAttr.u32PicWidth = cfg->main_width;
    chn_attr.stVencAttr.u32PicHeight = cfg->main_height;
    chn_attr.stVencAttr.u32BufSize = cfg->main_width * cfg->main_height * 3 / 4;
    chn_attr.stVencAttr.u32Profile = H264E_PROFILE_HIGH;
    chn_attr.stVencAttr.bByFrame = CVI_TRUE;
    /* Recorder uses PTS=DTS; keep an I/P GOP without frame reordering. */
    chn_attr.stGopAttr.enGopMode = VENC_GOPMODE_NORMALP;
    chn_attr.stGopAttr.stNormalP.s32IPQpDelta = 2;
    /* 以下字段对照 ipcamera 板端验证配置（缺 EsBufQueueEn 会导致编码一帧后停） */
    chn_attr.stVencAttr.bEsBufQueueEn = CVI_TRUE;
    chn_attr.stVencAttr.bIsoSendFrmEn = CVI_TRUE;
    chn_attr.stVencAttr.stAttrH264e.bRcnRefShareBuf = CVI_TRUE;
    chn_attr.stVencAttr.stAttrH264e.bSingleLumaBuf = CVI_TRUE;

    /* 帧率与 sensor 匹配（对照 ipcamera vencchn0: src=30/dst=30，
     * 不匹配会导致 VENC 帧率控制持续丢帧） */
    CVI_U32 sns_fps = (CVI_U32)aov_sensor_get_cfg()->sns_cfg.f32FrameRate[0];

    chn_attr.stRcAttr.enRcMode = VENC_RC_MODE_H264CBR;
    chn_attr.stRcAttr.stH264Cbr.u32BitRate = cfg->bitrate_kbps;
    chn_attr.stRcAttr.stH264Cbr.u32SrcFrameRate = sns_fps;
    chn_attr.stRcAttr.stH264Cbr.fr32DstFrameRate = sns_fps;
    chn_attr.stRcAttr.stH264Cbr.u32Gop = sns_fps * 2;
    chn_attr.stRcAttr.stH264Cbr.u32StatTime = 2;

    CVI_S32 ret = CVI_VENC_CreateChn(VENC_CHN_MAIN, &chn_attr);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_VENC_CreateChn failed: 0x%x", ret);
        return -1;
    }

    g_venc_ready = 1;
    /* CreateChn initializes the public RC defaults, but enc_impl's QP bounds
     * are zero until SetRcParam forwards them to the hardware RC context.
     * Match the SDK sample's explicit Get/Set sequence before any encoding. */
    VENC_RC_PARAM_S rc_param;
    memset(&rc_param, 0, sizeof(rc_param));
    ret = CVI_VENC_GetRcParam(VENC_CHN_MAIN, &rc_param);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_VENC_GetRcParam failed: 0x%x", ret);
        return -1;
    }
    rc_param.s32FirstFrameStartQp = 35;
    rc_param.stParamH264Cbr.u32MinIprop = 1;
    rc_param.stParamH264Cbr.u32MaxIprop = 10;
    rc_param.stParamH264Cbr.u32MinQp = 20;
    rc_param.stParamH264Cbr.u32MaxQp = 51;
    rc_param.stParamH264Cbr.u32MinIQp = 20;
    rc_param.stParamH264Cbr.u32MaxIQp = 51;
    rc_param.stParamH264Cbr.s32MaxReEncodeTimes = 0;
    ret = CVI_VENC_SetRcParam(VENC_CHN_MAIN, &rc_param);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_VENC_SetRcParam failed: 0x%x", ret);
        return -1;
    }
    AOV_LOG("VENC RC applied: first_qp=35 I/P_qp=20..51 Iprop=1..10 target=%dkbps",
            cfg->bitrate_kbps);

    /* 获取 fd 用于 poll */
    g_venc_fd = CVI_VENC_GetFd(VENC_CHN_MAIN);
    if (g_venc_fd < 0) {
        AOV_ERR("CVI_VENC_GetFd failed");
        return -1;
    }

    AOV_LOG("VENC init done (H.264 CBR %dkbps, %dfps); capture waits for services", cfg->bitrate_kbps, cfg->high_fps);
    return 0;
}

/**
 * @brief 绑定 VI → VPSS → VENC
 */
/**
 * @brief 绑定 VPSS CHN0 → VENC
 * 必须在 CVI_VENC_CreateChn 之前执行（对照 ipcamera app_ipcam_venc.c:
 * bind 先于 CreateChn，VENC 创建时从绑定关系获取输入源，否则 PixFmt N/A 编码器不工作）
 */
static int pipeline_bind_vpss_venc(void)
{
    CVI_S32 ret;

    MMF_CHN_S vpss_src = {CVI_ID_VPSS, VPSS_GRP_MAIN, VPSS_CHN_MAIN};
    MMF_CHN_S venc_dst = {CVI_ID_VENC, 0, VENC_CHN_MAIN};
    ret = CVI_SYS_Bind(&vpss_src, &venc_dst);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("bind VPSS→VENC failed: 0x%x", ret);
        return -1;
    }

    g_bound = 1;
    AOV_LOG("bind VPSS→VENC done");
    return 0;
}

int aov_pipeline_init(const AOV_CONFIG_S *cfg)
{
    CVI_S32 ret;

    if (!cfg) {
        return -1;
    }

    /* 系统初始化 */
    if (g_sys_ready) return -1;
    ret = CVI_SYS_Init();
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_SYS_Init failed: 0x%x", ret);
        return -1;
    }

    g_sys_ready = 1;
    /* VB */
    if (pipeline_vb_init(cfg) != 0) {
        return -1;
    }

    /* VI-VPSS 模式：VI_OFFLINE_VPSS_ONLINE */
    VI_VPSS_MODE_S vi_vpss_mode;
    memset(&vi_vpss_mode, 0, sizeof(vi_vpss_mode));
    vi_vpss_mode.aenMode[0] = VI_OFFLINE_VPSS_ONLINE;
    ret = CVI_SYS_SetVIVPSSMode(&vi_vpss_mode);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_SYS_SetVIVPSSMode failed: 0x%x", ret);
        return -1;
    }

    /* Sensor 初始化（MIPI 上电 + probe，必须先于 VI dev） */
    if (aov_sensor_init() != 0) {
        return -1;
    }

    /* VI dev/pipe */
    if (pipeline_vi_init(cfg) != 0) {
        return -1;
    }

    /* ISP 初始化 */
    if (pipeline_isp_init(cfg) != 0) {
        return -1;
    }

    /* 算法/参数上下文已就绪，先加载PQ再启动ISP线程；每次启动只加载一次。
     * PQ 路径与是否必需由 sensor profile 决定：184 保持缺失即失败；
     * cv190-sc2331 暂无调优 bin，缺失/失败仅告警，继续用驱动默认参数。 */
    {
        const char *pq_path = aov_sensor_get_pq_path();
        int pq_required = aov_sensor_pq_required();
        if (!pq_path) {
            AOV_ERR("no ISP PQ path for profile %s", aov_sensor_get_profile_name());
            return -1;
        }
        if (access(pq_path, R_OK) != 0) {
            if (pq_required) {
                AOV_ERR("ISP PQ %s missing: %s", pq_path, strerror(errno));
                return -1;
            }
            AOV_WARN("ISP PQ %s absent; continue with driver defaults (optional for %s)",
                     pq_path, aov_sensor_get_profile_name());
        } else if (pipeline_load_pq(pq_path) != 0) {
            if (pq_required) {
                return -1;
            }
            AOV_WARN("ISP PQ %s load failed; continue with driver defaults (optional for %s)",
                     pq_path, aov_sensor_get_profile_name());
        }
    }

    /* ISP 运行 + sensor init（顺序对照 ipcamera Vi_Init） */
    if (pipeline_isp_start() != 0) {
        return -1;
    }

    /* VI chn（对照 ini vi_cfg_chn0） */
    if (pipeline_vi_chn_init(cfg) != 0) {
        return -1;
    }

    /* VPSS */
    if (pipeline_vpss_init(cfg) != 0) {
        return -1;
    }

    /* 绑定 VPSS→VENC（必须在 VENC CreateChn 之前） */
    if (aov_osd_init(cfg, VPSS_GRP_MAIN, VPSS_CHN_MAIN) != 0) {
        AOV_ERR("OSD init failed");
        return -1;
    }
    if (pipeline_bind_vpss_venc() != 0) {
        aov_osd_deinit();
        return -1;
    }

    /* VENC */
    if (pipeline_venc_init(cfg) != 0) {
        aov_osd_deinit();
        return -1;
    }

    /* 注意：VI→VPSS 不需要 bind（VI_OFFLINE_VPSS_ONLINE 硬件直连）；
     * VPSS CHN0→VENC 的 bind 已在 VENC CreateChn 之前完成 */

    AOV_LOG("pipeline init completed");
    return 0;
}

void aov_pipeline_deinit(void)
{
    aov_osd_deinit();
    /* Unbind */
    MMF_CHN_S vpss_src = {CVI_ID_VPSS, VPSS_GRP_MAIN, VPSS_CHN_MAIN};
    MMF_CHN_S venc_dst = {CVI_ID_VENC, 0, VENC_CHN_MAIN};
    if (g_bound) CVI_SYS_UnBind(&vpss_src, &venc_dst);
    g_bound = 0;

    /* VENC */
    if (g_venc_started) CVI_VENC_StopRecvFrame(VENC_CHN_MAIN);
    g_venc_started = 0;
    if (g_venc_ready) CVI_VENC_DestroyChn(VENC_CHN_MAIN);
    g_venc_ready = 0;

    /* VPSS */
    if (g_vpss_running) CVI_VPSS_StopGrp(VPSS_GRP_MAIN);
    g_vpss_running = 0;
    if (g_vpss_main_ready) CVI_VPSS_DisableChn(VPSS_GRP_MAIN, VPSS_CHN_MAIN);
    if (g_vpss_sub_ready) CVI_VPSS_DisableChn(VPSS_GRP_MAIN, VPSS_CHN_SUB);
    if (g_vpss_ready) CVI_VPSS_DestroyGrp(VPSS_GRP_MAIN);
    g_vpss_main_ready = g_vpss_sub_ready = g_vpss_ready = 0;

    /* Stop ISP before releasing VI, and reap the thread on both normal and
     * partial initialization exits. MemInit may succeed before ISP Init. */
    if (g_isp_ready) CVI_ISP_Exit(VI_PIPE_ID);
    if (g_isp_thread_started) pthread_join(g_isp_thread, NULL);
    g_isp_ready = g_isp_thread_started = 0;
    ALG_LIB_S lib = {.s32Id = VI_PIPE_ID};
    snprintf(lib.acLibName, sizeof(lib.acLibName), "%s", CVI_AWB_LIB_NAME);
    if (g_awb_ready) CVI_AWB_UnRegister(VI_PIPE_ID, &lib);
    snprintf(lib.acLibName, sizeof(lib.acLibName), "%s", CVI_AE_LIB_NAME);
    if (g_ae_ready) CVI_AE_UnRegister(VI_PIPE_ID, &lib);
    g_awb_ready = g_ae_ready = 0;

    /* VI */
    if (g_vi_chn_ready) CVI_VI_DisableChn(VI_PIPE_ID, VI_CHN_ID);
    if (g_vi_pipe_started) CVI_VI_StopPipe(VI_PIPE_ID);
    if (g_vi_pipe_ready) CVI_VI_DestroyPipe(VI_PIPE_ID);
    if (g_vi_dev_ready) CVI_VI_DisableDev(VI_DEV_ID);
    g_vi_chn_ready = g_vi_pipe_started = g_vi_pipe_ready = g_vi_dev_ready = 0;

    /* VB & SYS */
    if (g_vb_ready) CVI_VB_Exit();
    if (g_sys_ready) CVI_SYS_Exit();
    g_vb_ready = g_sys_ready = 0;

    g_venc_fd = -1;
    AOV_LOG("pipeline deinit done");
}

int aov_pipeline_get_venc_fd(void)
{
    return g_venc_fd;
}

int aov_pipeline_start_venc(void)
{
    if (g_venc_started) return 0;
    VENC_RECV_PIC_PARAM_S param = {.s32RecvPicNum = -1};
    CVI_S32 ret = CVI_VENC_StartRecvFrame(VENC_CHN_MAIN, &param);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_VENC_StartRecvFrame failed: 0x%x", ret);
        return -1;
    }
    g_venc_started = 1;
    AOV_LOG("VENC capture started after services ready");
    return 0;
}

/* Caller has gated VI input and released/drained the old frames. StopGrp
 * removes prebuilt online jobs; StartGrp snapshots the new region config. */
int aov_pipeline_set_vpss_running(int running)
{
    if (g_vpss_running == !!running) return 0;
    CVI_S32 ret = running ? CVI_VPSS_StartGrp(VPSS_GRP_MAIN) :
                           CVI_VPSS_StopGrp(VPSS_GRP_MAIN);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("VPSS %s failed: 0x%x", running ? "restart" : "stop", ret);
        return -1;
    }
    g_vpss_running = !!running;
    return 0;
}

int aov_pipeline_get_venc_stream(VENC_STREAM_S *stream, int timeout_ms)
{
    if (!stream) {
        return -1;
    }

    /* 先 poll 等待 fd 可读 */
    struct pollfd pfd;
    pfd.fd = g_venc_fd;
    pfd.events = POLLIN;

    int ret = poll(&pfd, 1, timeout_ms);
    if (ret <= 0) {
        return -1; /* 超时或错误 */
    }

    /* 查询状态 */
    VENC_CHN_STATUS_S status;
    CVI_S32 s32Ret = CVI_VENC_QueryStatus(VENC_CHN_MAIN, &status);
    if (s32Ret != CVI_SUCCESS || status.u32CurPacks == 0) {
        return -1;
    }

    /* 分配 pack 内存 */
    /* The Linux ioctl reads at least two input packs. Clear their contents. */
    CVI_U32 capacity = status.u32CurPacks < 2 ? 2 : status.u32CurPacks;
    stream->pstPack = (VENC_PACK_S *)calloc(capacity, sizeof(VENC_PACK_S));
    if (!stream->pstPack) {
        AOV_ERR("malloc VENC_PACK_S failed");
        return -1;
    }
    stream->u32PackCount = status.u32CurPacks;

    /* 获取码流 */
    s32Ret = CVI_VENC_GetStream(VENC_CHN_MAIN, stream, timeout_ms);
    if (s32Ret != CVI_SUCCESS) {
        free(stream->pstPack);
        stream->pstPack = NULL;
        return -1;
    }
    if (!stream->u32PackCount) {
        AOV_LOG("CVI_VENC_GetStream returned no packs; retrying");
        free(stream->pstPack);
        stream->pstPack = NULL;
        return -1;
    }

    return 0;
}

int aov_pipeline_release_venc_stream(VENC_STREAM_S *stream)
{
    if (!stream) {
        return -1;
    }

    CVI_S32 ret = CVI_VENC_ReleaseStream(VENC_CHN_MAIN, stream);
    if (ret != CVI_SUCCESS)
        AOV_ERR("CVI_VENC_ReleaseStream failed seq=%u packs=%u ret=0x%x",
                stream->u32Seq, stream->u32PackCount, (unsigned int)ret);
    if (stream->pstPack) {
        free(stream->pstPack);
        stream->pstPack = NULL;
    }

    return (ret == CVI_SUCCESS) ? 0 : -1;
}

int aov_pipeline_get_detect_frame(VIDEO_FRAME_INFO_S *frame, int timeout_ms)
{
    if (!frame) {
        return -1;
    }

    CVI_S32 ret = CVI_VPSS_GetChnFrame(VPSS_GRP_MAIN, VPSS_CHN_SUB, frame, timeout_ms);
    return (ret == CVI_SUCCESS) ? 0 : -1;
}

int aov_pipeline_release_detect_frame(VIDEO_FRAME_INFO_S *frame)
{
    if (!frame) {
        return -1;
    }

    CVI_S32 ret = CVI_VPSS_ReleaseChnFrame(VPSS_GRP_MAIN, VPSS_CHN_SUB, frame);
    return (ret == CVI_SUCCESS) ? 0 : -1;
}

int aov_pipeline_request_idr(void)
{
    CVI_S32 ret = CVI_VENC_RequestIDR(VENC_CHN_MAIN, CVI_TRUE);
    return (ret == CVI_SUCCESS) ? 0 : -1;
}

int aov_pipeline_set_aov_mode(int enable)
{
    CVI_S32 ret = CVI_SYS_SetAOVMode(enable ? CVI_TRUE : CVI_FALSE);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("CVI_SYS_SetAOVMode(%d) failed: 0x%x", enable, ret);
        return -1;
    }
    AOV_LOG("AOV mode set to %d", enable);
    return (ret == CVI_SUCCESS) ? 0 : -1;
}
