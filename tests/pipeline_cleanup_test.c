/* Inject failures into actual pipeline/main initialization. The SDK mock
 * rejects duplicate acquisition, unowned teardown and incorrect ordering. */
#include <assert.h>
#include <stdio.h>
#include <pthread.h>
#include <string.h>
#include <unistd.h>

static const char *pq_path;
static int missing_pq;
static FILE *test_fopen(const char *path, const char *mode)
{
    if (!strcmp(path, "/mnt/sd/aov_v1.1.bin"))
        return missing_pq ? NULL : fopen(pq_path, mode);
    return fopen(path, mode);
}
/* PQ presence probe mirrors the fopen redirection (profile pq_path below). */
static int test_access(const char *path, int mode)
{
    if (!strcmp(path, "/mnt/sd/aov_v1.1.bin"))
        return missing_pq ? -1 : 0;
    return access(path, mode);
}
#define fopen test_fopen
#define access test_access
#include "../src/aov_pipeline.c"
#undef access
#undef fopen
#undef AOV_LOG_TAG
#define main demo_main
#include "../src/main.c"
#undef main

enum resource { SYS, VB, DEV, PIPE, PIPE_RUNNING, VI_CHANNEL, AE, AWB, ISP,
                VPSS, MAIN_CHN, SUB_CHN, BIND, VENC, CAPTURE, VPSS_RUNNING,
                RESOURCES };
static int live[RESOURCES], calls, fail_at;
static pthread_mutex_t isp_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t isp_cond = PTHREAD_COND_INITIALIZER;
static int isp_stop, isp_threads;
static int step(void) { return ++calls == fail_at ? -1 : 0; }
static int acquire(enum resource r)
{
    assert(!live[r]);
    int ret = step();
    if (!ret) live[r] = 1;
    return ret;
}
static int release(enum resource r) { assert(live[r]); live[r] = 0; return 0; }
#define SIMPLE(name, args) CVI_S32 name args { return step(); }
#define ACQUIRE(name, args, r) CVI_S32 name args { return acquire(r); }
#define RELEASE(name, args, r) CVI_S32 name args { return release(r); }

ACQUIRE(CVI_SYS_Init, (void), SYS)
CVI_S32 CVI_SYS_Exit(void)
{ for (int r = VB; r < RESOURCES; ++r) assert(!live[r]); return release(SYS); }
SIMPLE(CVI_VB_SetConfig, (const VB_CONFIG_S *config))
ACQUIRE(CVI_VB_Init, (void), VB)
RELEASE(CVI_VB_Exit, (void), VB)
SIMPLE(CVI_SYS_SetVIVPSSMode, (const VI_VPSS_MODE_S *mode))
SIMPLE(CVI_VI_SetDevBindAttr, (VI_DEV dev, const VI_DEV_BIND_PIPE_S *attr))
SIMPLE(CVI_VI_SetDevAttr, (VI_DEV dev, const VI_DEV_ATTR_S *attr))
ACQUIRE(CVI_VI_EnableDev, (VI_DEV dev), DEV)
RELEASE(CVI_VI_DisableDev, (VI_DEV dev), DEV)
ACQUIRE(CVI_VI_CreatePipe, (VI_PIPE pipe, const VI_PIPE_ATTR_S *attr), PIPE)
CVI_S32 CVI_VI_DestroyPipe(VI_PIPE pipe)
{ assert(!live[PIPE_RUNNING] && !live[ISP]); return release(PIPE); }
ACQUIRE(CVI_VI_StartPipe, (VI_PIPE pipe), PIPE_RUNNING)
RELEASE(CVI_VI_StopPipe, (VI_PIPE pipe), PIPE_RUNNING)
SIMPLE(CVI_VI_SetChnAttr, (VI_PIPE pipe, VI_CHN chn, VI_CHN_ATTR_S *attr))
ACQUIRE(CVI_VI_EnableChn, (VI_PIPE pipe, VI_CHN chn), VI_CHANNEL)
RELEASE(CVI_VI_DisableChn, (VI_PIPE pipe, VI_CHN chn), VI_CHANNEL)
CVI_S32 CVI_VI_GetDevAttr(VI_DEV dev, VI_DEV_ATTR_S *attr)
{ memset(attr, 0, sizeof(*attr)); return step(); }
ACQUIRE(CVI_AE_Register, (VI_PIPE pipe, ALG_LIB_S *lib), AE)
ACQUIRE(CVI_AWB_Register, (VI_PIPE pipe, ALG_LIB_S *lib), AWB)
RELEASE(CVI_AE_UnRegister, (VI_PIPE pipe, ALG_LIB_S *lib), AE)
RELEASE(CVI_AWB_UnRegister, (VI_PIPE pipe, ALG_LIB_S *lib), AWB)
SIMPLE(CVI_ISP_SetBindAttr, (VI_PIPE pipe, const ISP_BIND_ATTR_S *attr))
CVI_S32 CVI_ISP_MemInit(VI_PIPE pipe)
{
    int ret = acquire(ISP);
    pthread_mutex_lock(&isp_lock); isp_stop = 0; pthread_mutex_unlock(&isp_lock);
    return ret;
}
SIMPLE(CVI_ISP_SetPubAttr, (VI_PIPE pipe, const ISP_PUB_ATTR_S *attr))
CVI_S32 CVI_ISP_GetPubAttr(VI_PIPE pipe, ISP_PUB_ATTR_S *attr)
{ memset(attr, 0, sizeof(*attr)); return step(); }
CVI_S32 CVI_ISP_GetStatisticsConfig(VI_PIPE pipe, ISP_STATISTICS_CFG_S *cfg)
{ memset(cfg, 0, sizeof(*cfg)); return step(); }
SIMPLE(CVI_ISP_SetStatisticsConfig, (VI_PIPE pipe, const ISP_STATISTICS_CFG_S *cfg))
SIMPLE(CVI_ISP_Init, (VI_PIPE pipe))
CVI_S32 CVI_ISP_Run(VI_PIPE pipe)
{
    pthread_mutex_lock(&isp_lock);
    ++isp_threads;
    while (!isp_stop) pthread_cond_wait(&isp_cond, &isp_lock);
    --isp_threads;
    pthread_mutex_unlock(&isp_lock);
    return 0;
}
CVI_S32 CVI_ISP_Exit(VI_PIPE pipe)
{
    pthread_mutex_lock(&isp_lock);
    isp_stop = 1; pthread_cond_broadcast(&isp_cond);
    pthread_mutex_unlock(&isp_lock);
    return release(ISP);
}
CVI_S32 CVI_BIN_LoadParamFromBinEx(enum CVI_BIN_SECTION_ID id, CVI_U8 *data, CVI_U32 size)
{ assert(id == CVI_BIN_ID_ISP0 && size > sizeof(CVI_BIN_HEADER)); return step(); }
SIMPLE(CVI_BIN_SetBinName, (WDR_MODE_E mode, const CVI_CHAR *path))
SIMPLE(CVI_SNS_SetSnsInit, (VI_PIPE pipe))
SIMPLE(CVI_VPSS_SetMode, (const VPSS_MODE_S *mode))
ACQUIRE(CVI_VPSS_CreateGrp, (VPSS_GRP grp, const VPSS_GRP_ATTR_S *attr), VPSS)
CVI_S32 CVI_VPSS_DestroyGrp(VPSS_GRP grp)
{ assert(!live[MAIN_CHN] && !live[SUB_CHN] && !live[VPSS_RUNNING]); return release(VPSS); }
SIMPLE(CVI_VPSS_SetChnAttr, (VPSS_GRP grp, VPSS_CHN chn, const VPSS_CHN_ATTR_S *attr))
SIMPLE(CVI_VPSS_SetChnBufWrapAttr, (VPSS_GRP grp, VPSS_CHN chn, const VPSS_CHN_BUF_WRAP_S *attr))
CVI_S32 CVI_VPSS_EnableChn(VPSS_GRP grp, VPSS_CHN chn)
{ return acquire(chn ? SUB_CHN : MAIN_CHN); }
CVI_S32 CVI_VPSS_DisableChn(VPSS_GRP grp, VPSS_CHN chn)
{ return release(chn ? SUB_CHN : MAIN_CHN); }
ACQUIRE(CVI_VPSS_StartGrp, (VPSS_GRP grp), VPSS_RUNNING)
RELEASE(CVI_VPSS_StopGrp, (VPSS_GRP grp), VPSS_RUNNING)
ACQUIRE(CVI_SYS_Bind, (const MMF_CHN_S *src, const MMF_CHN_S *dst), BIND)
RELEASE(CVI_SYS_UnBind, (const MMF_CHN_S *src, const MMF_CHN_S *dst), BIND)
ACQUIRE(CVI_VENC_CreateChn, (VENC_CHN chn, const VENC_CHN_ATTR_S *attr), VENC)
CVI_S32 CVI_VENC_DestroyChn(VENC_CHN chn)
{ assert(!live[CAPTURE]); return release(VENC); }
CVI_S32 CVI_VENC_GetRcParam(VENC_CHN chn, VENC_RC_PARAM_S *param)
{ memset(param, 0, sizeof(*param)); return step(); }
SIMPLE(CVI_VENC_SetRcParam, (VENC_CHN chn, const VENC_RC_PARAM_S *param))
CVI_S32 CVI_VENC_GetFd(VENC_CHN chn) { return step() ? -1 : 42; }
ACQUIRE(CVI_VENC_StartRecvFrame, (VENC_CHN chn, const VENC_RECV_PIC_PARAM_S *param), CAPTURE)
RELEASE(CVI_VENC_StopRecvFrame, (VENC_CHN chn), CAPTURE)

static SENSOR_CFG_S sensor;
int aov_sensor_init(void) { return step(); }
const SENSOR_CFG_S *aov_sensor_get_cfg(void) { return &sensor; }
/* Profile getters are pure lookups in the real implementation: no step(),
 * keeping the injected-failure call count identical to aov_pipeline_init. */
int aov_sensor_select_profile(void) { return 0; }
const char *aov_sensor_get_profile_name(void) { return "cv184-cv2003"; }
const char *aov_sensor_get_model_path(void) { return "/mnt/sd/mock.bmodel"; }
const char *aov_sensor_get_pq_path(void) { return "/mnt/sd/aov_v1.1.bin"; }
int aov_sensor_pq_required(void) { return 1; }
CVI_S32 CVI_SYS_SetAOVMode(CVI_BOOL enable) { return step(); }
int aov_osd_init(const AOV_CONFIG_S *cfg, int grp, int chn) { return step(); }
void aov_osd_deinit(void) {}
int aov_platform_init(const AOV_CONFIG_S *cfg) { return 0; }
void aov_platform_deinit(void) {}
/* If a nonfatal pipeline call fails, force main through its detection-error
 * path instead of running the rest of the application. */
int aov_detect_init(const char *path, float threshold) { return -1; }
void aov_detect_deinit(void) {}
int aov_record_init(const AOV_CONFIG_S *cfg) { assert(0); return -1; }
int aov_record_close(void) { assert(0); return -1; }
int aov_state_init(const AOV_CONFIG_S *cfg) { assert(0); return -1; }
int aov_state_is_running(void) { assert(0); return 0; }
void aov_state_stop(void) { assert(0); }

static void assert_clean(void)
{
    for (int r = 0; r < RESOURCES; ++r) assert(!live[r]);
    assert(!isp_threads && aov_pipeline_get_venc_fd() == -1);
}
static void restart(const AOV_CONFIG_S *cfg)
{
    fail_at = calls = missing_pq = 0;
    assert(aov_pipeline_init(cfg) == 0);
    assert(aov_pipeline_start_venc() == 0);
    assert(aov_pipeline_set_vpss_running(1) == 0);
    aov_pipeline_deinit(); assert_clean();
    aov_pipeline_deinit(); assert_clean();
}
int main(int argc, char **argv)
{
    assert(argc == 2); pq_path = argv[1];
    sensor.sns_cfg.f32FrameRate[0] = 30;
    AOV_CONFIG_S cfg = aov_config_get_default();
    assert(aov_pipeline_init(&cfg) == 0);
    int init_calls = calls;
    aov_pipeline_deinit(); assert_clean();
    for (int failure = 1; failure <= init_calls; ++failure) {
        calls = 0; fail_at = failure;
        assert(demo_main(0, NULL) == -1);
        assert_clean(); restart(&cfg);
    }
    missing_pq = 1;
    assert(demo_main(0, NULL) == -1); assert_clean(); restart(&cfg);
    printf("Pipeline: %d injected SDK failures + missing input; main cleanup, restart, active ISP join and repeated teardown PASS\n", init_calls);
    return 0;
}
