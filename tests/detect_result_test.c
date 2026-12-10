/* Actual detector and main; mock SDK inference and media/platform lifecycle. */
#include <assert.h>
#include "../src/aov_detect.c"
#undef AOV_LOG_TAG
#define main demo_main
#include "../src/main.c"
#undef main

static unsigned int count, releases, images;
static int detection_ret;
static unsigned int metadata_width = 448, metadata_height = 256;
static int create_fails, open_ret, threshold_ret;
static unsigned int creates, opens, thresholds, closes, destroys;
static int handle_live, model_open;
static int platform_live, pipeline_live;

int aov_platform_init(const AOV_CONFIG_S *cfg)
{ assert(cfg && !platform_live); platform_live = 1; return 0; }
void aov_platform_deinit(void)
{ assert(platform_live && !pipeline_live); platform_live = 0; }
int aov_pipeline_init(const AOV_CONFIG_S *cfg)
{ assert(cfg && platform_live && !pipeline_live); pipeline_live = 1; return 0; }
void aov_pipeline_deinit(void)
{ assert(pipeline_live && !handle_live && !model_open); pipeline_live = 0; }
/* Initialization errors must exit before recording or worker startup. */
int aov_record_init(const AOV_CONFIG_S *cfg) { (void)cfg; assert(0); return -1; }
int aov_record_close(void) { assert(0); return -1; }
int aov_state_init(const AOV_CONFIG_S *cfg) { (void)cfg; assert(0); return -1; }
void aov_state_stop(void) { assert(0); }
int aov_state_is_running(void) { assert(0); return 0; }
/* Sensor profile getters: pure lookups, main consumes the model path. */
int aov_sensor_select_profile(void) { return 0; }
const char *aov_sensor_get_profile_name(void) { return "cv184-cv2003"; }
const char *aov_sensor_get_model_path(void) { return "/mnt/sd/mock.bmodel"; }

TDLHandle TDL_CreateHandle(const int32_t device)
{
    assert(device == 0 && !handle_live);
    ++creates;
    if (create_fails) return NULL;
    handle_live = 1;
    return (TDLHandle)1;
}

int32_t TDL_OpenModel(TDLHandle handle, const TDLModel model, const char *path,
                     const char *config, const int device)
{
    assert(handle == (TDLHandle)1 && handle_live && !model_open);
    assert(model == TDL_MODEL_YOLOV8N_DET_MONITOR_PERSON && path && *path);
    assert(!config && device == 0);
    ++opens;
    if (!open_ret) model_open = 1;
    return open_ret;
}

int32_t TDL_SetModelThreshold(TDLHandle handle, const TDLModel model, float threshold)
{
    assert(handle == (TDLHandle)1 && handle_live && model_open);
    assert(model == TDL_MODEL_YOLOV8N_DET_MONITOR_PERSON && threshold == 0.6f);
    ++thresholds;
    return threshold_ret;
}

int32_t TDL_CloseModel(TDLHandle handle, const TDLModel model)
{
    assert(handle == (TDLHandle)1 && handle_live && model_open);
    assert(model == TDL_MODEL_YOLOV8N_DET_MONITOR_PERSON);
    model_open = 0;
    ++closes;
    return 0;
}

int32_t TDL_DestroyHandle(TDLHandle handle)
{
    assert(handle == (TDLHandle)1 && handle_live && !model_open);
    handle_live = 0;
    ++destroys;
    return 0;
}

static void check_init_failures(void)
{
    for (int fault = 0; fault < 3; ++fault) {
        create_fails = fault == 0;
        open_ret = fault == 1 ? -5 : 0;
        threshold_ret = fault == 2 ? -7 : 0;
        unsigned int old_closes = closes, old_destroys = destroys;
        assert(aov_detect_init("person.bmodel", 0.6f) == -1);
        assert(!g_tdl_handle && !handle_live && !model_open);
        assert(closes == old_closes + (fault == 2));
        assert(destroys == old_destroys + (fault != 0));
        VIDEO_FRAME_INFO_S frame = {0};
        aov_detect_result_s result;
        memset(&result, 0xff, sizeof(result));
        assert(aov_detect_run(&frame, &result) == -1);
        assert(!result.person_count && !result.box_count && !result.width && !result.height);
        aov_detect_deinit(); /* Failed initialization leaves nothing to release. */
        assert(closes == old_closes + (fault == 2));
        assert(destroys == old_destroys + (fault != 0));

        create_fails = open_ret = threshold_ret = 0;
        assert(!aov_detect_init("person.bmodel", 0.6f));
        assert(g_tdl_handle && handle_live && model_open);
        unsigned int old_creates = creates, old_opens = opens, old_thresholds = thresholds;
        assert(!aov_detect_init("person.bmodel", 0.6f));
        assert(creates == old_creates && opens == old_opens && thresholds == old_thresholds);
        aov_detect_deinit();
        assert(!g_tdl_handle && !handle_live && !model_open);
        old_closes = closes; old_destroys = destroys;
        aov_detect_deinit();
        assert(closes == old_closes && destroys == old_destroys);
    }
    puts("detector create/model/threshold failures, cleanup and reinitialization: PASS");

    threshold_ret = -7;
    unsigned int old_closes = closes, old_destroys = destroys;
    assert(demo_main(0, NULL) == -1);
    assert(!g_tdl_handle && !handle_live && !model_open && !pipeline_live && !platform_live);
    assert(closes == old_closes + 1 && destroys == old_destroys + 1);
    threshold_ret = 0;
    puts("main rejects threshold failure before recording/workers and cleans media/platform: PASS");
}

TDLImage TDL_WrapFrame(void *frame, bool own, bool preprocessed)
{ assert(frame && !own && !preprocessed); return (TDLImage)1; }

int32_t TDL_Detection(TDLHandle handle, const TDLModel model, TDLImage image, TDLObject *meta)
{
    assert(handle && image && model == TDL_MODEL_YOLOV8N_DET_MONITOR_PERSON);
    meta->size = count; meta->width = metadata_width; meta->height = metadata_height;
    if (count) {
        meta->info = calloc(count, sizeof(*meta->info));
        assert(meta->info);
        for (unsigned int i = 0; i < count; ++i) {
            meta->info[i].box = (TDLBox){10 + i, 20 + i, 100 + i, 200 + i};
            meta->info[i].score = 0.65f + i * 0.001f;
        }
    }
    return detection_ret;
}
int32_t TDL_ReleaseObjectMeta(TDLObject *meta)
{
    ++releases;
    if (meta->info) {
        memset(meta->info, 0xee, meta->size * sizeof(*meta->info));
        free(meta->info);
    }
    memset(meta, 0, sizeof(*meta));
    return 0;
}
int32_t TDL_DestroyImage(TDLImage image) { assert(image); ++images; return 0; }

int main(void)
{
    check_init_failures();
    VIDEO_FRAME_INFO_S frame = {0};
    frame.stVFrame.u32Width = 448; frame.stVFrame.u32Height = 256;
    aov_detect_result_s result;
    assert(!aov_detect_init("person.bmodel", 0.6f));
    count = AOV_DETECT_MAX_BOXES + 5;
    assert(!aov_detect_run(&frame, &result));
    assert(result.person_count == (int)count && result.box_count == AOV_DETECT_MAX_BOXES);
    assert(result.width == 448 && result.height == 256);
    assert(releases == 1 && images == 1);
    for (unsigned int i = 0; i < result.box_count; ++i) {
        assert(result.boxes[i].x1 == 10 + i && result.boxes[i].y2 == 200 + i);
        assert(result.boxes[i].score == 0.65f + i * 0.001f); /* Survives SDK free. */
    }
    metadata_width = 640; metadata_height = 384; count = 1;
    assert(!aov_detect_run(&frame, &result) && result.width == 640 && result.height == 384);
    metadata_width = metadata_height = count = 0;
    assert(!aov_detect_run(&frame, &result) && !result.person_count && !result.box_count);
    assert(result.width == 448 && result.height == 256);
    count = 2; detection_ret = -7;
    assert(aov_detect_run(&frame, &result) == -1);
    assert(!result.person_count && !result.box_count && releases == 4 && images == 4);
    aov_detect_deinit();
    assert(!g_tdl_handle && !handle_live && !model_open);
    puts("detector owned boxes/scores, count cap, coordinates, empty/error metadata cleanup: PASS");
    return 0;
}
