/* Real SDK query/acquisition functions are supplied by the Python runner.
 * OSAL locks are real pthread locks; MMIO, queues and RGN objects are mocks. */
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef int s32, vpss_grp, vpss_chn, rgn_handle;
typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
#define RGN_MAX_LAYER_VPSS 2
#define RGN_MAX_NUM_VPSS 2
#define ERR_VPSS_ILLEGAL_PARAM (-1)
#define ERR_RGN_NOT_SUPPORT (-2)
#define ERR_RGN_NOT_PERM (-3)
#define ERR_RGN_ILLEGAL_PARAM (-4)
#define ERR_RGN_BUSY (-5)
#define DBG_ERR 0
#define RGN_ERR 0
#define RGN_INFO 0
#define TRACE_VPSS(...) ((void)0)
#define TRACE_RGN(...) ((void)0)
#define OVERLAY_RGN 1
#define OVERLAYEX_RGN 2
#define ID_VPSS 3
#define E_MODULE_VPSS 4
#define RGN_ODEC_LAYER_VPSS 1
#define RGN_NORMAL_LAYER_VPSS 0
#define VPSS_CB_IS_RGN_ADDR_IN_USE 5

struct rgn_cfg {
    struct { u64 phy_addr; } param[RGN_MAX_NUM_VPSS];
    struct { unsigned int attached_ow; } odec;
};
struct vpss_job {
    int grp_id;
    struct { struct { struct rgn_cfg rgn_cfg[2]; } chn_cfg[1]; } cfg;
    struct vpss_job *next;
};
struct queue { struct vpss_job *first; };
struct vpss_hal_ctx { pthread_mutex_t task_lock; struct queue job_online_queue; };
struct vpss_chn_ctx { rgn_handle rgn_handle[2][2]; struct rgn_cfg rgn_cfg[2]; };
struct vpss_grp_ctx {
    pthread_mutex_t lock;
    int is_started;
    struct vpss_chn_ctx chn_ctxs[1];
    void *hal_ctx_ptr;
};
struct vpss_ctx { struct vpss_grp_ctx *grp_ctx[1]; };
typedef struct { int mod_id; } mmf_chn_s;
typedef struct { u64 phy_addr; int compressed; } rgn_canvas_info_s;
struct rgn_ctx {
    struct { int type; struct { struct { unsigned int canvas_num; } overlay, overlay_ex; } unattr; } region;
    mmf_chn_s chn;
    struct { int show; } chn_attr;
    rgn_canvas_info_s canvas_info[2];
    unsigned int canvas_idx;
    int canvas_get;
};
struct _rgn_is_addr_in_use_cb_param {
    mmf_chn_s chn;
    rgn_handle handle;
    u32 layer;
    u64 addr;
    u8 in_use;
};

static struct vpss_hal_ctx hal = {.task_lock = PTHREAD_MUTEX_INITIALIZER};
static struct vpss_grp_ctx grp = {.lock = PTHREAD_MUTEX_INITIALIZER, .hal_ctx_ptr = &hal};
static struct vpss_ctx ctx = {.grp_ctx = {&grp}};
static struct rgn_ctx region;
static struct { unsigned int canvas_idx; } rgn_prc_ctx[1];
static u64 register_addr;
static unsigned int register_reads, sleep_ms, callbacks;
static pthread_mutex_t observer_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t observer_cond = PTHREAD_COND_INITIALIZER;
static int observe_query, query_entered, query_finished;

static int check_vpss_id(int group, int channel, struct vpss_ctx *context)
{ return group || channel || !context ? ERR_VPSS_ILLEGAL_PARAM : 0; }
static void osal_mutex_lock(pthread_mutex_t *lock)
{
    if (lock == &grp.lock) {
        assert(!pthread_mutex_lock(&observer_lock));
        if (observe_query) {
            query_entered = 1;
            assert(!pthread_cond_broadcast(&observer_cond));
        }
        assert(!pthread_mutex_unlock(&observer_lock));
    }
    assert(!pthread_mutex_lock(lock));
}
static void osal_mutex_unlock(pthread_mutex_t *lock)
{ assert(!pthread_mutex_unlock(lock)); }
static void osal_spin_lock_irqsave(pthread_mutex_t *lock, unsigned long *flags)
{ *flags = 0; assert(!pthread_mutex_lock(lock)); }
static void osal_spin_unlock_irqrestore(pthread_mutex_t *lock, unsigned long *flags)
{ (void)flags; assert(!pthread_mutex_unlock(lock)); }
static void vpss_get_gop_addr(u8 device, u32 layer, u8 window, u64 *addr)
{ (void)device; (void)layer; (void)window; ++register_reads; *addr = register_addr; }
#define osal_list_for_each_entry(item, queue, member) \
    for ((item) = (queue)->first; (item); (item) = (item)->next)
static int check_rgn_handle(struct rgn_ctx **out, rgn_handle handle)
{ if (handle != 1) return -1; *out = &region; return 0; }
static unsigned int _rgn_proc_get_idx(rgn_handle handle) { (void)handle; return 0; }
static void osal_msleep(unsigned int ms) { sleep_ms += ms; }
s32 vpss_is_rgn_addr_in_use(vpss_grp, vpss_chn, u32, rgn_handle, u64, u8 *, struct vpss_ctx *, u8);
static int _rgn_call_cb(int module, int operation, void *data)
{
    assert(module == E_MODULE_VPSS && operation == VPSS_CB_IS_RGN_ADDR_IN_USE);
    struct _rgn_is_addr_in_use_cb_param *param = data;
    ++callbacks;
    return vpss_is_rgn_addr_in_use(0, 0, param->layer, param->handle,
                                 param->addr, &param->in_use, &ctx, 0);
}

#include "sdk_canvas_functions.h"

static void reset(int started, int compressed)
{
    const u32 layer = compressed ? RGN_ODEC_LAYER_VPSS : RGN_NORMAL_LAYER_VPSS;
    grp.is_started = started;
    memset(grp.chn_ctxs, 0, sizeof(grp.chn_ctxs));
    grp.chn_ctxs[0].rgn_handle[layer][0] = 1;
    grp.chn_ctxs[0].rgn_cfg[layer].param[0].phy_addr = 0x1000;
    hal.job_online_queue.first = NULL;
    memset(&region, 0, sizeof(region));
    region.region.type = OVERLAY_RGN;
    region.region.unattr.overlay.canvas_num = 2;
    region.chn.mod_id = ID_VPSS;
    region.chn_attr.show = 1;
    region.canvas_info[0] = (rgn_canvas_info_s){0x1000, compressed};
    region.canvas_info[1] = (rgn_canvas_info_s){0x2000, compressed};
    register_addr = 0x1000;
    register_reads = sleep_ms = callbacks = 0;
}

static void query(int expected, u32 layer)
{
    u8 in_use = 255;
    assert(!vpss_is_rgn_addr_in_use(0, 0, layer, 1, 0x2000, &in_use, &ctx, 0));
    assert(in_use == expected);
}

static void *query_thread(void *unused)
{
    (void)unused;
    query(0, RGN_ODEC_LAYER_VPSS);
    assert(!pthread_mutex_lock(&observer_lock));
    query_finished = 1;
    assert(!pthread_mutex_unlock(&observer_lock));
    return NULL;
}

int main(void)
{
    for (int compressed = 0; compressed <= 1; ++compressed) {
        const u32 layer = compressed ? RGN_ODEC_LAYER_VPSS : RGN_NORMAL_LAYER_VPSS;
        struct vpss_job job = {.grp_id = 0};
        rgn_canvas_info_s canvas;
        reset(0, compressed); register_addr = 0x2000;
        query(0, layer); assert(!register_reads);
        assert(!rgn_get_canvas_info(1, &canvas) && region.canvas_get);
        assert(callbacks == 1 && sleep_ms == 4);
        reset(0, compressed); grp.chn_ctxs[0].rgn_cfg[layer].param[0].phy_addr = 0x2000;
        query(0, layer);
        assert(!rgn_get_canvas_info(1, &canvas) && sleep_ms == 4);

        reset(1, compressed); register_addr = 0x2000;
        query(1, layer);
        assert(rgn_get_canvas_info(1, &canvas) == ERR_RGN_BUSY);
        assert(!region.canvas_get && callbacks == 101 && sleep_ms == 404);
        reset(1, compressed); grp.chn_ctxs[0].rgn_cfg[layer].param[0].phy_addr = 0x2000;
        query(1, layer);
        assert(rgn_get_canvas_info(1, &canvas) == ERR_RGN_BUSY);
        for (int started = 0; started <= 1; ++started) {
            reset(started, compressed);
            job.cfg.chn_cfg[0].rgn_cfg[layer].param[0].phy_addr = 0x2000;
            hal.job_online_queue.first = &job;
            query(1, layer);
            assert(rgn_get_canvas_info(1, &canvas) == ERR_RGN_BUSY);
        }
        reset(0, compressed);
        u8 in_use = 255;
        assert(vpss_is_rgn_addr_in_use(0, 0, layer, 9, 0x2000, &in_use, &ctx, 0) == -1);
        assert(vpss_is_rgn_addr_in_use(0, 0, 99, 1, 0x2000, &in_use, &ctx, 0) == ERR_VPSS_ILLEGAL_PARAM);
        assert(!rgn_get_canvas_info(1, &canvas));
        assert(rgn_get_canvas_info(1, &canvas) == ERR_RGN_NOT_PERM);
        printf("%s canvas: stopped stale references released; running/queued BUSY and input guards retained PASS\n",
               compressed ? "compressed" : "normal");
    }

    /* Model StopGrp's transaction: it holds grp.lock while removing jobs.
     * A concurrent query must wait until cleanup releases that lock. */
    reset(1, 1); register_addr = 0x2000;
    struct vpss_job pending = {.grp_id = 0};
    pending.cfg.chn_cfg[0].rgn_cfg[1].param[0].phy_addr = 0x2000;
    hal.job_online_queue.first = &pending;
    assert(!pthread_mutex_lock(&grp.lock));
    grp.is_started = 0;
    observe_query = 1;
    pthread_t thread;
    assert(!pthread_create(&thread, NULL, query_thread, NULL));
    assert(!pthread_mutex_lock(&observer_lock));
    while (!query_entered) assert(!pthread_cond_wait(&observer_cond, &observer_lock));
    assert(!query_finished);
    assert(!pthread_mutex_unlock(&observer_lock));
    hal.job_online_queue.first = NULL;
    assert(!pthread_mutex_unlock(&grp.lock));
    assert(!pthread_join(thread, NULL) && query_finished);
    puts("query waits for stop transaction; stopped acquisition then succeeds PASS");
    return 0;
}
