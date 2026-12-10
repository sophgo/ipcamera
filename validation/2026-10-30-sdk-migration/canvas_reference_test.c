
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
typedef int s32, vpss_grp, vpss_chn, rgn_handle;
typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
#define RGN_MAX_LAYER_VPSS 2
#define RGN_MAX_NUM_VPSS 2
#define ERR_VPSS_ILLEGAL_PARAM (-1)
#define DBG_ERR 0
#define TRACE_VPSS(...) ((void)0)
struct rgn_cfg { struct { u64 phy_addr; } param[2]; struct { unsigned int attached_ow; } odec; };
struct vpss_job { int grp_id; struct { struct { struct rgn_cfg rgn_cfg[2]; } chn_cfg[1]; } cfg; struct vpss_job *next; };
struct queue { struct vpss_job *first; };
struct vpss_hal_ctx { int task_lock; struct queue job_online_queue; };
struct vpss_chn_ctx { rgn_handle rgn_handle[2][2]; struct rgn_cfg rgn_cfg[2]; };
struct vpss_grp_ctx { int lock, is_started; struct vpss_chn_ctx chn_ctxs[1]; void *hal_ctx_ptr; };
struct vpss_ctx { struct vpss_grp_ctx *grp_ctx[1]; };
static u64 register_addr;
static int check_vpss_id(int grp, int chn, struct vpss_ctx *ctx) { return grp || chn || !ctx; }
static void osal_mutex_lock(int *p) { (void)p; }
static void osal_mutex_unlock(int *p) { (void)p; }
static void osal_spin_lock_irqsave(int *p, unsigned long *flags) { (void)p; *flags=0; }
static void osal_spin_unlock_irqrestore(int *p, unsigned long *flags) { (void)p; (void)flags; }
static void vpss_get_gop_addr(u8 dev, u32 layer, u8 window, u64 *addr) { (void)dev; (void)layer; (void)window; *addr=register_addr; }
#define osal_list_for_each_entry(item, queue, member) for ((item)=(queue)->first; (item); (item)=(item)->next)

/* Exact function extracted from current SDK; surrounding OSAL/MMIO is mocked. */
s32 vpss_is_rgn_addr_in_use(vpss_grp grp_id, vpss_chn chn_id, u32 layer,
		rgn_handle handle, u64 addr, u8 *in_use, struct vpss_ctx *ctx, u8 dev_idx)
{
	s32 ret, i, j;
	u8 ow_inst;
	u64 hw_addr = 0;
	struct vpss_grp_ctx *grp_ctx;
	struct vpss_chn_ctx *chn_ctx;
	struct vpss_hal_ctx *hal_ctx;
	struct vpss_job *job_item;
	unsigned long flags;

	*in_use = 0;

	ret = check_vpss_id(grp_id, chn_id, ctx);
	if (ret != 0)
		return ret;

	if (layer >= RGN_MAX_LAYER_VPSS) {
		TRACE_VPSS(DBG_ERR, "invalid layer(%d), vpss only has gop0 & gop1\n", layer);
		return ERR_VPSS_ILLEGAL_PARAM;
	}

	grp_ctx = ctx->grp_ctx[grp_id];
	chn_ctx = &grp_ctx->chn_ctxs[chn_id];
	osal_mutex_lock(&grp_ctx->lock);

	for (i = 0; i < RGN_MAX_NUM_VPSS; ++i) {
		if (chn_ctx->rgn_handle[layer][i] == handle) {
			ow_inst = i;
			break;
		}
	}
	if (i == RGN_MAX_NUM_VPSS) {
		osal_mutex_unlock(&grp_ctx->lock);
		return -1;
	}

	// check hardware register (current active job)
	vpss_get_gop_addr(dev_idx, layer, ow_inst, &hw_addr);
	if (hw_addr == addr) {
		*in_use = 1;
		osal_mutex_unlock(&grp_ctx->lock);
		return 0;
	}

	if (chn_ctx->rgn_cfg[layer].param[chn_ctx->rgn_cfg[layer].odec.attached_ow].phy_addr == addr) {
		*in_use = 1;
		osal_mutex_unlock(&grp_ctx->lock);
		return 0;
	}

	// check all jobs in job_online_queue
	hal_ctx = (struct vpss_hal_ctx *)grp_ctx->hal_ctx_ptr;
	if (hal_ctx) {
		osal_spin_lock_irqsave(&hal_ctx->task_lock, &flags);
		osal_list_for_each_entry(job_item, &hal_ctx->job_online_queue, list) {
			if (job_item->grp_id != grp_id)
				continue;
			for (j = 0; j < RGN_MAX_NUM_VPSS; j++) {
				if (job_item->cfg.chn_cfg[chn_id].rgn_cfg[layer].param[j].phy_addr == addr) {
					*in_use = 1;
					osal_spin_unlock_irqrestore(&hal_ctx->task_lock, &flags);
					osal_mutex_unlock(&grp_ctx->lock);
					return 0;
				}
			}
		}
		osal_spin_unlock_irqrestore(&hal_ctx->task_lock, &flags);
	}

	osal_mutex_unlock(&grp_ctx->lock);
	return 0;
}

int main(void) {
    struct vpss_hal_ctx hal={0};
    struct vpss_grp_ctx grp={.hal_ctx_ptr=&hal, .is_started=0};
    struct vpss_ctx ctx={.grp_ctx={&grp}};
    struct vpss_job job={.grp_id=0};
    const u64 candidate=0x2000, other=0x1000;
    u8 in_use;
    grp.chn_ctxs[0].rgn_handle[1][0]=1;
    grp.chn_ctxs[0].rgn_cfg[1].param[0].phy_addr=other;
    register_addr=candidate;
    assert(!vpss_is_rgn_addr_in_use(0,0,1,1,candidate,&in_use,&ctx,0) && in_use==1);
    puts("stopped group + stale GOP register: in_use=1 PASS");
    register_addr=other;
    grp.chn_ctxs[0].rgn_cfg[1].param[0].phy_addr=candidate;
    assert(!vpss_is_rgn_addr_in_use(0,0,1,1,candidate,&in_use,&ctx,0) && in_use==1);
    puts("stopped group + retained channel configuration: in_use=1 PASS");
    grp.chn_ctxs[0].rgn_cfg[1].param[0].phy_addr=other;
    job.cfg.chn_cfg[0].rgn_cfg[1].param[0].phy_addr=candidate;
    hal.job_online_queue.first=&job;
    assert(!vpss_is_rgn_addr_in_use(0,0,1,1,candidate,&in_use,&ctx,0) && in_use==1);
    puts("stopped group + queued snapshot: in_use=1 PASS");
    hal.job_online_queue.first=NULL;
    assert(!vpss_is_rgn_addr_in_use(0,0,1,1,candidate,&in_use,&ctx,0) && in_use==0);
    puts("stopped group + no address references: in_use=0 PASS");
    grp.is_started=1; register_addr=candidate;
    assert(!vpss_is_rgn_addr_in_use(0,0,1,1,candidate,&in_use,&ctx,0) && in_use==1);
    puts("running group + hardware reference: in_use=1 PASS");
    return 0;
}
