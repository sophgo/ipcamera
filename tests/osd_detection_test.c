/* Actual OSD renderer and coordinate transform with SDK region operations mocked. */
#include <assert.h>
#include <stdlib.h>
#include <time.h>
static time_t wall_second = 1609459199;
static time_t test_time(time_t *out)
{ if (out) *out = wall_second; return wall_second; }
#define time test_time
#include "../src/aov_osd.c"
#undef time
#include "osd_cmpr.h" /* Real SDK color parser used by compressed canvas. */

static int created[3], attached[3], pending, gets, commits, bitmap_updates;
static POINT_S positions[3];
static int fail_commit, fail_attach;
static RGN_CANVAS_CMPR_ATTR_S canvas_attr, published_attr;
static RGN_CMPR_OBJ_ATTR_S canvas_objs[AOV_DETECT_MAX_BOXES], published_objs[AOV_DETECT_MAX_BOXES];

CVI_S32 CVI_RGN_Create(RGN_HANDLE h, const RGN_ATTR_S *a)
{
    assert(h < 3 && !created[h] && a->enType == OVERLAY_RGN);
    assert(a->unAttr.stOverlay.u32CanvasNum == 2);
    if (h == OSD_BOX_HANDLE) {
        assert(a->unAttr.stOverlay.enPixelFormat == PIXEL_FORMAT_ARGB_8888);
        assert(a->unAttr.stOverlay.stCompressInfo.enOSDCompressMode == OSD_COMPRESS_MODE_HW);
        assert(a->unAttr.stOverlay.stCompressInfo.u32CompressedSize == OSD_BOX_BYTES);
    }
    created[h] = 1; return 0;
}
CVI_S32 CVI_RGN_AttachToChn(RGN_HANDLE h, const MMF_CHN_S *c, const RGN_CHN_ATTR_S *a)
{
    assert(created[h] && c->enModId == CVI_ID_VPSS && c->s32DevId == 0 && c->s32ChnId == 0);
    assert(a->bShow);
    if (fail_attach && h == (unsigned int)fail_attach) return -1;
    positions[h] = a->unChnAttr.stOverlayChn.stPoint;
    attached[h] = 1; return 0;
}
CVI_S32 CVI_RGN_SetBitMap(RGN_HANDLE h, const BITMAP_S *b)
{
    assert(h == OSD_HANDLE || h == OSD_TIME_HANDLE);
    assert(b->u32Width == (h == OSD_HANDLE ? OSD_WIDTH : OSD_TIME_WIDTH) && b->u32Height == OSD_HEIGHT);
    assert(b->enPixelFormat == PIXEL_FORMAT_ARGB_1555);
    ++bitmap_updates; return 0;
}
CVI_S32 CVI_RGN_GetCanvasInfo(RGN_HANDLE h, RGN_CANVAS_INFO_S *c)
{
    assert(h == OSD_BOX_HANDLE && created[h] && !pending);
    pending = 1; ++gets;
    c->pstCanvasCmprAttr = &canvas_attr; c->pstObjAttr = canvas_objs; return 0;
}
CVI_S32 CVI_RGN_UpdateCanvas(RGN_HANDLE h)
{
    assert(h == OSD_BOX_HANDLE && pending && canvas_attr.u32ObjNum <= AOV_DETECT_MAX_BOXES);
    assert(canvas_attr.enPixelFormat == PIXEL_FORMAT_ARGB_8888);
    for (unsigned int i = 0; i < canvas_attr.u32ObjNum; ++i) {
        RGBA c = get_color((uint8_t *)&canvas_objs[i].stRgnRect.u32Color, OSD_ARGB8888);
        assert(c.a == 255); /* Exercise SDK interpretation, not a guessed RGB preview. */
    }
    if (fail_commit) return -1;
    published_attr = canvas_attr;
    memcpy(published_objs, canvas_objs, canvas_attr.u32ObjNum * sizeof(*canvas_objs));
    pending = 0; ++commits; return 0;
}
CVI_S32 CVI_RGN_DetachFromChn(RGN_HANDLE h, const MMF_CHN_S *c)
{ (void)c; assert(attached[h]); attached[h] = 0; return 0; }
CVI_S32 CVI_RGN_Destroy(RGN_HANDLE h)
{ assert(created[h] && !attached[h]); created[h] = 0; return 0; }

static void export_preview(const char *directory, const char *name)
{
    char path[512]; snprintf(path, sizeof(path), "%s/%s.ppm", directory, name);
    FILE *f = fopen(path, "wb"); assert(f);
    fprintf(f, "P6\n1920 1080\n255\n");
    for (int y = 0; y < 1080; ++y) for (int x = 0; x < 1920; ++x) {
        unsigned char rgb[3] = {0, 0, 0};
        int ox = x - 16, oy = y - 16;
        if (ox >= 0 && ox < OSD_WIDTH && oy >= 0 && oy < OSD_HEIGHT) {
            uint16_t pixel = g_bitmap[oy * OSD_WIDTH + ox];
            if (pixel & 0x8000) {
                rgb[0] = ((pixel >> 10) & 31) * 255 / 31;
                rgb[1] = ((pixel >> 5) & 31) * 255 / 31;
                rgb[2] = (pixel & 31) * 255 / 31;
            }
        }
        int tx = x - g_time_x;
        if (tx >= 0 && tx < OSD_TIME_WIDTH && oy >= 0 && oy < OSD_HEIGHT) {
            uint16_t pixel = g_time_bitmap[oy * OSD_TIME_WIDTH + tx];
            if (pixel & 0x8000) {
                rgb[0] = ((pixel >> 10) & 31) * 255 / 31;
                rgb[1] = ((pixel >> 5) & 31) * 255 / 31;
                rgb[2] = (pixel & 31) * 255 / 31;
            }
        }
        for (unsigned int i = 0; i < published_attr.u32ObjNum; ++i) {
            RGN_RECT_ATTR_S *r = &published_objs[i].stRgnRect;
            int rx = x - r->stRect.s32X, ry = y - r->stRect.s32Y;
            uint32_t color = r->u32Color;
            RGBA parsed = get_color((uint8_t *)&color, OSD_ARGB8888);
            if (parsed.a && rx >= 0 && ry >= 0 && (unsigned int)rx < r->stRect.u32Width && (unsigned int)ry < r->stRect.u32Height &&
                (rx < 4 || ry < 4 || (unsigned int)rx >= r->stRect.u32Width - 4 || (unsigned int)ry >= r->stRect.u32Height - 4)) {
                rgb[0] = (color >> 16) & 255;
                rgb[1] = (color >> 8) & 255;
                rgb[2] = color & 255;
            }
        }
        assert(fwrite(rgb, 1, 3, f) == 3);
    }
    assert(!fclose(f));
}

int main(int argc, char **argv)
{
    assert(argc == 2); setenv("TZ", "UTC0", 1); tzset();
    uint32_t reference_color = 0xffff00ff;
    RGBA old = get_color((uint8_t *)&reference_color, OSD_ARGB1555);
    RGBA fixed = get_color((uint8_t *)&reference_color, OSD_ARGB8888);
    assert(old.a == 0 && fixed.a == 255); /* Reproduce the missing-box bug. */
    puts("SDK color parser: old ARGB1555 alpha=0; fixed ARGB8888 alpha=255: PASS");
    AOV_CONFIG_S cfg = aov_config_get_default();
    assert(!aov_osd_init(&cfg, 0, 0));
    assert(created[0] && created[1] && created[2] && attached[0] && attached[1] && attached[2] && !pending);
    assert(positions[OSD_HANDLE].s32X == 16 && positions[OSD_HANDLE].s32Y == 16);
    assert(positions[OSD_TIME_HANDLE].s32X == 1552 && positions[OSD_TIME_HANDLE].s32Y == 16);
    assert(positions[OSD_TIME_HANDLE].s32X + OSD_TIME_WIDTH == 1920 - 16);
    assert(!(positions[OSD_TIME_HANDLE].s32X & 1));
    assert(!g_bitmap[0] && !g_time_bitmap[0]); /* Rounded transparent corners. */
    assert(g_bitmap[20 * OSD_WIDTH + 12] != rgb1555(OSD_PANEL_RGB)); /* Mode accent. */
    uint16_t label_copy[OSD_HEIGHT * OSD_WIDTH];
    memcpy(label_copy, g_bitmap, sizeof(label_copy));
    assert(!strcmp(g_time_label, "2020-12-31 23:59:59"));
    int text_updates = bitmap_updates;
    assert(!aov_osd_update_time() && bitmap_updates == text_updates);
    ++wall_second;
    assert(!aov_osd_update_time() && bitmap_updates == text_updates + 1);
    assert(!memcmp(label_copy, g_bitmap, sizeof(label_copy))); /* Time cannot repaint the mode. */
    assert(!strcmp(g_time_label, "2021-01-01 00:00:00")); /* No AI call required. */
    text_updates = bitmap_updates;
    aov_detect_result_s result = {.person_count = 1, .box_count = 1, .width = 448, .height = 256,
                                 .boxes = {{224, 128, 448, 256, 0.9f}}};
    assert(!aov_osd_update_detection(&result));
    assert(bitmap_updates == text_updates); /* Drawing never updates the clock. */
    RECT_S r = published_objs[0].stRgnRect.stRect;
    assert(r.s32X == 960 && r.s32Y == 540 && r.u32Width == 960 && r.u32Height == 540);
    assert(published_objs[0].stRgnRect.u32Color == 0xffff00ff && !published_objs[0].stRgnRect.u32IsFill);
    assert(!aov_osd_update_detection(&result) && bitmap_updates == text_updates); /* Same second. */
    result.box_count = 4;
    result.boxes[0] = (aov_detect_box_s){-20, -30, 500, 300, 0.8f};
    result.boxes[1] = (aov_detect_box_s){NAN, 0, 200, 100, 0.8f};
    result.boxes[2] = (aov_detect_box_s){200, 100, 100, 50, 0.8f};
    result.boxes[3] = (aov_detect_box_s){1, 1, 1.1f, 1.1f, 0.8f};
    assert(!aov_osd_update_detection(&result) && published_attr.u32ObjNum == 1);
    r = published_objs[0].stRgnRect.stRect;
    assert(!r.s32X && !r.s32Y && r.u32Width == 1920 && r.u32Height == 1080);
    result.box_count = AOV_DETECT_MAX_BOXES + 9;
    for (unsigned int i = 0; i < AOV_DETECT_MAX_BOXES; ++i)
        result.boxes[i] = (aov_detect_box_s){180, 60, 260, 200, 0.7f};
    assert(!aov_osd_update_detection(&result) && published_attr.u32ObjNum == AOV_DETECT_MAX_BOXES);
    result.box_count = 1; result.boxes[0] = (aov_detect_box_s){180, 60, 260, 200, 0.7f};
    assert(!aov_osd_update_detection(&result));
    export_preview(argv[1], "osd_overlay");
    assert(!aov_osd_clear_detection() && !published_attr.u32ObjNum);
    int empty_gets = gets;
    assert(!aov_osd_clear_detection() && gets == empty_gets);
    fail_commit = 1;
    assert(aov_osd_update_detection(&result) == -1 && pending);
    ++wall_second;
    assert(!aov_osd_update_time() && !strcmp(g_time_label, "2021-01-01 00:00:01"));
    /* Failed box commit does not prevent recording time from advancing. */
    int before_gets = gets;
    assert(aov_osd_update_detection(&result) == -1 && gets == before_gets);
    fail_commit = 0;
    assert(!aov_osd_update_detection(&result) && !pending && gets == before_gets);
    assert(!aov_osd_set_mode(1));
    assert(g_bitmap[20 * OSD_WIDTH + 12] == rgb1555(0x22c7e6));
    export_preview(argv[1], "osd_aov");
    result.box_count = 0;
    assert(!aov_osd_update_detection(&result) && !published_attr.u32ObjNum && g_low);
    empty_gets = gets;
    wall_second += 3600; /* STR sleep: refresh to current wall time upon wake. */
    assert(!aov_osd_update_time() && !strcmp(g_time_label, "2021-01-01 01:00:01"));
    assert(gets == empty_gets && !published_attr.u32ObjNum);
    wall_second -= 3600; /* User clock correction backwards is also displayed. */
    assert(!aov_osd_update_time() && !strcmp(g_time_label, "2021-01-01 00:00:01"));
    wall_second = (time_t)-1;
    assert(aov_osd_update_time() == -1 && g_time_second == 1609459201);
    wall_second = 1609459202;
    assert(!aov_osd_update_time() && !strcmp(g_time_label, "2021-01-01 00:00:02"));
    aov_osd_deinit(); assert(!created[0] && !created[1] && !created[2] && !attached[0] && !attached[1] && !attached[2]);
    fail_attach = 1;
    assert(aov_osd_init(&cfg, 0, 0) == -1 && !created[0] && !created[1] && !created[2]);
    fail_attach = OSD_TIME_HANDLE;
    assert(aov_osd_init(&cfg, 0, 0) == -1 && !created[0] && !created[1] && !created[2]);
    fail_attach = 0;
    cfg.main_width = 1280;
    assert(!aov_osd_init(&cfg, 0, 0) && g_time_x == 912);
    aov_osd_deinit();
    cfg.main_width = 640;
    assert(aov_osd_init(&cfg, 0, 0) == -1); /* Prevent the two text regions overlapping. */
    cfg.osd_enable = 0;
    assert(!aov_osd_init(&cfg, 0, 0) && !aov_osd_update_detection(&result) && !aov_osd_update_time());
    assert(gets == commits);
    puts("OSD left/right alignment, styled mode and independent clock, ARGB box opacity, scaling/clear/retry and 3-region cleanup: PASS");
    return 0;
}
