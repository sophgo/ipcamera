#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <time.h>

#include "aov_osd.h"
#include "cvi_region.h"

#define AOV_LOG_TAG "AOV_OSD"
#include "aov_log.h"

#define OSD_HANDLE 0
#define OSD_BOX_HANDLE 1
#define OSD_TIME_HANDLE 2
#define OSD_WIDTH 256
#define OSD_HEIGHT 48
#define OSD_TIME_WIDTH 352
#define OSD_BOX_BYTES (128 * 1024)
#define OSD_PANEL_RGB 0x14242e
#define OSD_TEXT_RGB 0xf4f7fa

#include "aov_osd_font.h"

static MMF_CHN_S g_channel;
static int g_created, g_attached;
static int g_time_created, g_time_attached;
static int g_time_x;
static int g_box_created, g_box_attached;
static RGN_CANVAS_INFO_S g_box_canvas;
static int g_box_canvas_pending;
static int g_visible_boxes = -1;
static unsigned int g_main_width, g_main_height;
static int g_low = -1;
static time_t g_time_second = (time_t)-1;
static char g_time_label[20];
static uint16_t g_bitmap[OSD_HEIGHT * OSD_WIDTH];
static uint16_t g_time_bitmap[OSD_HEIGHT * OSD_TIME_WIDTH];

static uint16_t rgb1555(unsigned int rgb)
{
    return 0x8000 | (((rgb >> 19) & 31) << 10) |
           (((rgb >> 11) & 31) << 5) | ((rgb >> 3) & 31);
}

static void render_panel(uint16_t *bitmap, int stride, int width)
{
    memset(bitmap, 0, stride * OSD_HEIGHT * sizeof(*bitmap));
    const int radius = 8;
    uint16_t background = rgb1555(OSD_PANEL_RGB);
    for (int y = 0; y < OSD_HEIGHT; ++y) {
        for (int x = 0; x < width; ++x) {
            int dx = x < radius ? radius - 1 - x : x >= width - radius ? x - (width - radius) : 0;
            int dy = y < radius ? radius - 1 - y : y >= OSD_HEIGHT - radius ? y - (OSD_HEIGHT - radius) : 0;
            if (dx * dx + dy * dy <= radius * radius)
                bitmap[y * stride + x] = background;
        }
    }
}

/* Embedded 4-bit coverage masks provide smooth glyph edges on the dark
 * panel; no target font files, heap allocation or font engine is needed. */
static void render_mask(uint16_t *bitmap, int stride, const unsigned char *mask,
                        int width, int left, int top)
{
    for (int y = 0; y < OSD_FONT_HEIGHT; ++y) {
        for (int x = 0; x < width; ++x) {
            unsigned int n = y * width + x;
            unsigned int coverage = (mask[n / 2] >> (n % 2 ? 0 : 4)) & 15;
            if (!coverage) continue;
            unsigned int rgb = 0;
            for (int shift = 0; shift <= 16; shift += 8) {
                unsigned int fg = (OSD_TEXT_RGB >> shift) & 255;
                unsigned int bg = (OSD_PANEL_RGB >> shift) & 255;
                rgb |= ((fg * coverage + bg * (15 - coverage) + 7) / 15) << shift;
            }
            bitmap[(top + y) * stride + left + x] = rgb1555(rgb);
        }
    }
}

static int commit_text(RGN_HANDLE handle, uint16_t *data, unsigned int width)
{
    BITMAP_S bitmap = {0};
    bitmap.enPixelFormat = PIXEL_FORMAT_ARGB_1555;
    bitmap.u32Width = width;
    bitmap.u32Height = OSD_HEIGHT;
    bitmap.pData = data;
    CVI_S32 ret = CVI_RGN_SetBitMap(handle, &bitmap);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("text handle=%u update failed: %#x", handle, ret);
        return -1;
    }
    return 0;
}

static int update_text(int low)
{
    int width = low ? OSD_AOV_TEXT_WIDTH : OSD_NORMAL_TEXT_WIDTH;
    render_panel(g_bitmap, OSD_WIDTH, width + 42);
    uint16_t accent = rgb1555(low ? 0x22c7e6 : 0x48d597);
    for (int y = 16; y < 32; ++y)
        for (int x = 12; x < 16; ++x)
            g_bitmap[y * OSD_WIDTH + x] = accent;
    render_mask(g_bitmap, OSD_WIDTH, low ? g_aov_text_mask : g_normal_text_mask,
                width, 28, 6);
    return commit_text(OSD_HANDLE, g_bitmap, OSD_WIDTH);
}

static int update_date_text(void)
{
    render_panel(g_time_bitmap, OSD_TIME_WIDTH, OSD_TIME_WIDTH);
    for (size_t n = 0; g_time_label[n]; ++n) {
        char c = g_time_label[n];
        int glyph = c >= '0' && c <= '9' ? c - '0' : c == '-' ? 10 : c == ':' ? 11 : 12;
        const unsigned char *mask = g_time_glyph_masks + glyph * OSD_TIME_CELL * OSD_FONT_HEIGHT / 2;
        render_mask(g_time_bitmap, OSD_TIME_WIDTH, mask, OSD_TIME_CELL,
                    12 + n * OSD_TIME_CELL, 6);
    }
    return commit_text(OSD_TIME_HANDLE, g_time_bitmap, OSD_TIME_WIDTH);
}

int aov_osd_set_mode(int low_fps)
{
    if (!g_created || g_low == !!low_fps) return 0;
    if (update_text(!!low_fps) != 0) return -1;
    g_low = !!low_fps;
    AOV_LOG("label=%s", low_fps ? "AOV MODE" : "NORMAL MODE");
    return 0;
}

static int update_boxes(const aov_detect_result_s *result)
{
    if (!g_box_created) return 0;
    if (!g_box_canvas_pending && g_visible_boxes == 0 && (!result || !result->box_count))
        return 0; /* Ordinary no-target LOW cycles need no rectangle commit. */
    /* A successful UpdateCanvas releases its mapping. On failure reuse that
     * pending canvas instead of acquiring another SDK mapping every frame. */
    if (!g_box_canvas_pending) {
        if (CVI_RGN_GetCanvasInfo(OSD_BOX_HANDLE, &g_box_canvas) != CVI_SUCCESS) return -1;
        g_box_canvas_pending = 1;
    }
    RGN_CANVAS_CMPR_ATTR_S *attr = g_box_canvas.pstCanvasCmprAttr;
    *attr = (RGN_CANVAS_CMPR_ATTR_S){
        .u32Width = g_main_width, .u32Height = g_main_height,
        .enPixelFormat = PIXEL_FORMAT_ARGB_8888, .u32BsSize = OSD_BOX_BYTES,
    };
    if (result && result->width && result->height) {
        unsigned int count = result->box_count;
        if (count > AOV_DETECT_MAX_BOXES) count = AOV_DETECT_MAX_BOXES;
        for (unsigned int i = 0; i < count; ++i) {
            const aov_detect_box_s *box = &result->boxes[i];
            if (!isfinite(box->x1) || !isfinite(box->y1) ||
                !isfinite(box->x2) || !isfinite(box->y2)) continue;
            float sx = (float)g_main_width / result->width;
            float sy = (float)g_main_height / result->height;
            int x1 = (int)floorf(fminf(g_main_width, fmaxf(0, box->x1 * sx)));
            int y1 = (int)floorf(fminf(g_main_height, fmaxf(0, box->y1 * sy)));
            int x2 = (int)ceilf(fminf(g_main_width, fmaxf(0, box->x2 * sx)));
            int y2 = (int)ceilf(fminf(g_main_height, fmaxf(0, box->y2 * sy)));
            if (x2 - x1 < 4 || y2 - y1 < 4) continue;
            RGN_CMPR_OBJ_ATTR_S *obj = &g_box_canvas.pstObjAttr[attr->u32ObjNum++];
            *obj = (RGN_CMPR_OBJ_ATTR_S){.enObjType = RGN_CMPR_RECT};
            obj->stRgnRect.stRect = (RECT_S){x1, y1, x2 - x1, y2 - y1};
            obj->stRgnRect.u32Thick = 4;
            obj->stRgnRect.u32Color = 0xffff00ff; /* Same magenta as reference video. */
        }
    }
    /* UpdateCanvas releases the SDK canvas mapping, including a blank list. */
    unsigned int rendered_boxes = attr->u32ObjNum;
    if (CVI_RGN_UpdateCanvas(OSD_BOX_HANDLE) != CVI_SUCCESS) return -1;
    g_visible_boxes = rendered_boxes;
    g_box_canvas_pending = 0;
    return 0;
}

int aov_osd_update_detection(const aov_detect_result_s *result)
{
    if (!g_created) return 0;
    if (!result) return -1;
    return update_boxes(result);
}

int aov_osd_update_time(void)
{
    if (!g_time_created) return 0;
    time_t second = time(NULL);
    if (second == (time_t)-1) return -1;
    if (second == g_time_second) return 0;
    struct tm local;
    if (!localtime_r(&second, &local) ||
        !strftime(g_time_label, sizeof(g_time_label), "%Y-%m-%d %H:%M:%S", &local))
        return -1;
    if (update_date_text() != 0) return -1;
    g_time_second = second;
    return 0;
}

int aov_osd_clear_detection(void)
{
    return update_boxes(NULL);
}

void aov_osd_deinit(void)
{
    if (g_box_attached && CVI_RGN_DetachFromChn(OSD_BOX_HANDLE, &g_channel) != CVI_SUCCESS)
        AOV_ERR("detection detach failed");
    if (g_box_created && CVI_RGN_Destroy(OSD_BOX_HANDLE) != CVI_SUCCESS)
        AOV_ERR("detection destroy failed");
    if (g_time_attached && CVI_RGN_DetachFromChn(OSD_TIME_HANDLE, &g_channel) != CVI_SUCCESS)
        AOV_ERR("time detach failed");
    if (g_time_created && CVI_RGN_Destroy(OSD_TIME_HANDLE) != CVI_SUCCESS)
        AOV_ERR("time destroy failed");
    if (g_attached && CVI_RGN_DetachFromChn(OSD_HANDLE, &g_channel) != CVI_SUCCESS)
        AOV_ERR("detach failed");
    if (g_created && CVI_RGN_Destroy(OSD_HANDLE) != CVI_SUCCESS)
        AOV_ERR("destroy failed");
    g_attached = g_created = 0;
    g_time_attached = g_time_created = 0;
    g_box_attached = g_box_created = 0;
    g_box_canvas_pending = 0;
    g_visible_boxes = -1;
    memset(&g_box_canvas, 0, sizeof(g_box_canvas));
    g_low = -1;
    g_time_second = (time_t)-1;
    g_time_label[0] = '\0';
}

int aov_osd_init(const AOV_CONFIG_S *cfg, int vpss_group, int vpss_channel)
{
    if (!cfg || g_created) return -1;
    if (!cfg->osd_enable) return 0;
    if (cfg->osd_x < 0 || cfg->osd_y < 0 || cfg->osd_x % 2 || cfg->osd_y % 2 ||
        cfg->main_width < OSD_WIDTH + OSD_TIME_WIDTH + 16 || cfg->main_height < OSD_HEIGHT ||
        cfg->osd_x > (cfg->main_width - OSD_WIDTH - OSD_TIME_WIDTH - 16) / 2 ||
        cfg->osd_y > cfg->main_height - OSD_HEIGHT) return -1;
    g_time_x = (cfg->main_width - cfg->osd_x - OSD_TIME_WIDTH) & ~1;
    g_channel.enModId = CVI_ID_VPSS;
    g_channel.s32DevId = vpss_group;
    g_channel.s32ChnId = vpss_channel;
    RGN_ATTR_S attr = {0};
    attr.enType = OVERLAY_RGN;
    attr.unAttr.stOverlay.enPixelFormat = PIXEL_FORMAT_ARGB_1555;
    attr.unAttr.stOverlay.stSize.u32Width = OSD_WIDTH;
    attr.unAttr.stOverlay.stSize.u32Height = OSD_HEIGHT;
    attr.unAttr.stOverlay.u32CanvasNum = 2;
    attr.unAttr.stOverlay.stCompressInfo.enOSDCompressMode = OSD_COMPRESS_MODE_NONE;
    CVI_S32 ret = CVI_RGN_Create(OSD_HANDLE, &attr);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("create failed: %#x", ret);
        return -1;
    }
    g_created = 1;
    RGN_CHN_ATTR_S channel_attr = {0};
    channel_attr.bShow = CVI_TRUE;
    channel_attr.enType = OVERLAY_RGN;
    channel_attr.unChnAttr.stOverlayChn.stPoint.s32X = cfg->osd_x;
    channel_attr.unChnAttr.stOverlayChn.stPoint.s32Y = cfg->osd_y;
    ret = CVI_RGN_AttachToChn(OSD_HANDLE, &g_channel, &channel_attr);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("attach failed: %#x", ret);
        goto fail;
    }
    g_attached = 1;
    attr.unAttr.stOverlay.stSize.u32Width = OSD_TIME_WIDTH;
    ret = CVI_RGN_Create(OSD_TIME_HANDLE, &attr);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("time create failed: %#x", ret);
        goto fail;
    }
    g_time_created = 1;
    channel_attr.unChnAttr.stOverlayChn.stPoint.s32X = g_time_x;
    ret = CVI_RGN_AttachToChn(OSD_TIME_HANDLE, &g_channel, &channel_attr);
    if (ret != CVI_SUCCESS) {
        AOV_ERR("time attach failed: %#x", ret);
        goto fail;
    }
    g_time_attached = 1;
    if (aov_osd_set_mode(0) != 0) goto fail;
    if (aov_osd_update_time() != 0) goto fail;
    g_main_width = cfg->main_width;
    g_main_height = cfg->main_height;
    attr.unAttr.stOverlay.stSize.u32Width = g_main_width;
    attr.unAttr.stOverlay.stSize.u32Height = g_main_height;
    /* Rectangle colors are ARGB8888 (0xffff00ff). In an ARGB1555 canvas
     * the SDK reads just 0x00ff, whose alpha bit is zero: invisible boxes. */
    attr.unAttr.stOverlay.enPixelFormat = PIXEL_FORMAT_ARGB_8888;
    attr.unAttr.stOverlay.stCompressInfo.enOSDCompressMode = OSD_COMPRESS_MODE_HW;
    attr.unAttr.stOverlay.stCompressInfo.u32CompressedSize = OSD_BOX_BYTES;
    if (CVI_RGN_Create(OSD_BOX_HANDLE, &attr) != CVI_SUCCESS) goto fail;
    g_box_created = 1;
    channel_attr.unChnAttr.stOverlayChn.stPoint = (POINT_S){0, 0};
    if (CVI_RGN_AttachToChn(OSD_BOX_HANDLE, &g_channel, &channel_attr) != CVI_SUCCESS) goto fail;
    g_box_attached = 1;
    if (aov_osd_clear_detection() != 0) goto fail;
    AOV_LOG("styled mode left, recording datetime right (%d,%d); magenta detection boxes enabled",
            g_time_x, cfg->osd_y);
    return 0;
fail:
    aov_osd_deinit();
    return -1;
}
