#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aov_detect.h"
#include "tdl_sdk.h"

#define AOV_LOG_TAG "AOV_DETECT"
#include "aov_log.h"

static TDLHandle g_tdl_handle = NULL;

int aov_detect_init(const char *model_path, float threshold)
{
    if (!model_path) {
        AOV_ERR("model_path is NULL");
        return -1;
    }

    if (g_tdl_handle != NULL) {
        AOV_LOG("detect already initialized");
        return 0;
    }

    g_tdl_handle = TDL_CreateHandle(0);
    if (g_tdl_handle == NULL) {
        AOV_ERR("TDL_CreateHandle failed");
        return -1;
    }

    int32_t ret = TDL_OpenModel(g_tdl_handle, TDL_MODEL_YOLOV8N_DET_MONITOR_PERSON,
                                model_path, NULL, 0);
    if (ret != 0) {
        AOV_ERR("TDL_OpenModel failed: %d (path: %s)", ret, model_path);
        TDL_DestroyHandle(g_tdl_handle);
        g_tdl_handle = NULL;
        return -1;
    }

    ret = TDL_SetModelThreshold(g_tdl_handle, TDL_MODEL_YOLOV8N_DET_MONITOR_PERSON, threshold);
    if (ret != 0) {
        AOV_ERR("TDL_SetModelThreshold failed: %d", ret);
        aov_detect_deinit();
        return -1;
    }

    AOV_LOG("detect init done (model: %s, threshold: %.2f)", model_path, threshold);
    return 0;
}

void aov_detect_deinit(void)
{
    if (g_tdl_handle) {
        TDL_CloseModel(g_tdl_handle, TDL_MODEL_YOLOV8N_DET_MONITOR_PERSON);
        TDL_DestroyHandle(g_tdl_handle);
        g_tdl_handle = NULL;
        AOV_LOG("detect deinit done");
    }
}

int aov_detect_run(VIDEO_FRAME_INFO_S *frame, aov_detect_result_s *result)
{
    if (!frame || !result) {
        return -1;
    }

    memset(result, 0, sizeof(*result));

    if (!g_tdl_handle) {
        AOV_ERR("detect not initialized");
        return -1;
    }

    /* 包装帧为 TDL 图像对象 */
    TDLImage image = TDL_WrapFrame((void *)frame, false, false);
    if (!image) {
        AOV_ERR("TDL_WrapFrame failed");
        return -1;
    }

    /* 执行推理 */
    TDLObject obj_meta;
    memset(&obj_meta, 0, sizeof(TDLObject));

    int32_t ret = TDL_Detection(g_tdl_handle, TDL_MODEL_YOLOV8N_DET_MONITOR_PERSON,
                                image, &obj_meta);
    if (ret != 0) {
        AOV_ERR("TDL_Detection failed: %d", ret);
        TDL_ReleaseObjectMeta(&obj_meta);
        TDL_DestroyImage(image);
        return -1;
    }

    result->person_count = (int)obj_meta.size;
    result->width = obj_meta.width ? obj_meta.width : frame->stVFrame.u32Width;
    result->height = obj_meta.height ? obj_meta.height : frame->stVFrame.u32Height;
    result->box_count = obj_meta.size < AOV_DETECT_MAX_BOXES ? obj_meta.size : AOV_DETECT_MAX_BOXES;
    for (unsigned int i = 0; i < result->box_count; ++i) {
        const TDLObjectInfo *obj = &obj_meta.info[i];
        result->boxes[i] = (aov_detect_box_s){obj->box.x1, obj->box.y1, obj->box.x2,
                                          obj->box.y2, obj->score};
    }

    /* 释放资源 */
    TDL_ReleaseObjectMeta(&obj_meta);
    TDL_DestroyImage(image);

    return 0;
}
