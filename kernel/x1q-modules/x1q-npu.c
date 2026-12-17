// SPDX-License-Identifier: GPL-2.0-only
/*
 * SC-51A (SM8250 v2) NPU bring-up driver, out-of-tree module x1q-npu (Claude, 2026-12-05, docs/accel-bringup.md).
 *
 * Written for mainline 7.2 after reading Samsung's SM8250 kernel drivers/media/platform/msm/npu (msm_npu, GPL-2.0,
 * Copyright (c) 2017-2020 The Linux Foundation; github.com/jesec/android_kernel_samsung_sm8250 b9c0ceb):
 * the register map, the boot handshake and the IPC queue layout follow that driver; the code is new.
 *
 * Stage 1 (this file): bring the NPU up step by step and prove that its firmware runs and answers, from debugfs
 * (/sys/kernel/debug/x1q-npu/: write 1 to a step, read its result "ok ..." / "error ..."):
 *   power     interconnect votes, AOP "npu_on", CX at TURBO + NPU core GDSC, NPU_CC clocks (power level 0),
 *             LLCC slice (optional), RSC auto-ack, control registers cleared, IPC queue table written into the TCM
 *   fw_load   npu.mbn -> qcom_mdt_load into the reserved region (PAS id 23) -> qcom_scm_pas_auth_and_reset
 *   boot      wait for FW_CTRL_STATUS.MAIN_THREAD_READY, enable the IRQs, NOTIFY_PWR (post) and wait for its ack
 *   loopback  NPU_IPC_CMD_LOOPBACK on the APPS execute queue -> LOOPBACK_DONE on the APPS response queue
 *   off       PAS shutdown, IRQs off, clocks / GDSC / votes off (also done at module unload)
 *   status    read-only: state and the NPU's control registers
 * Stage 2: /dev/msm_npu with the ioctl ABI of Samsung's msm_npu (include/uapi/linux/msm_npu.h), for the stock
 * Android NPU user space (/vendor/lib64/libnpu.so, /vendor/bin/npu_launcher) in an Android chroot. Buffers are
 * dma-bufs (from x1q-ion) mapped through the NPU's SMMU. The call sequence was taken from running the stock programs
 * against a fake device under qemu (tools/accel/npusim, 2026-12-05): GET_INFO, GET_PROP 0x104/0x1005/0x106,
 * MAP_BUF, LOAD_NETWORK_V2, EXEC_NETWORK_V2 (sync), UNLOAD_NETWORK, UNMAP_BUF. Opening the device brings the NPU up
 * (power, firmware, boot) if it is not running yet. module parameter pwrlevel=0..4 (kona-v2 levels, default 0).
 */
#include <linux/clk.h>
#include <linux/debugfs.h>
#include <linux/dma-buf.h>
#include <linux/dma-mapping.h>
#include <linux/miscdevice.h>
#include <linux/poll.h>
#include <linux/uaccess.h>
#include <linux/workqueue.h>
#include <linux/delay.h>
#include <linux/firmware.h>
#include <linux/firmware/qcom/qcom_scm.h>
#include <linux/interconnect.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_reserved_mem.h>
#include <linux/platform_device.h>
#include <linux/pm_domain.h>
#include <linux/pm_runtime.h>
#include <linux/reset.h>
#include <linux/slab.h>
#include <linux/soc/qcom/llcc-qcom.h>
#include <linux/soc/qcom/mdt_loader.h>
#include <linux/soc/qcom/qcom_aoss.h>
#include <dt-bindings/power/qcom,rpmhpd.h>

#define NPU_PAS_ID			23
/* core registers (msm_npu npu_hw.h / npu_firmware.h) */
#define NPU_GPR0			0x100	/* FW_CTRL_STATUS */
#define NPU_GPR1			0x104	/* HOST_CTRL_STATUS */
#define NPU_GPR2			0x108	/* HOST_CTRL_VALUE */
#define NPU_GPR3			0x10c	/* FW_TO_HOST_EVENT */
#define NPU_GPR4			0x110	/* HOST_DSP_CTRL_STATUS: power up/down handshake with the cDSP */
#define NPU_GPR13			0x134	/* FW debug data */
#define NPU_CACHEMAP0_ATTR_IDn(n)	(0x800 + 4 * (n))
#define NPU_CACHEMAP0_ATTR_METADATA_IDn(n) (0x814 + 4 * (n))
#define NPU_CACHEMAP1_ATTR_IDn(n)	(0x830 + 4 * (n))
#define NPU_CACHEMAP1_ATTR_METADATA_IDn(n) (0x844 + 4 * (n))
#define NPU_CACHEMAP_SCID_MASK		0x1f
#define NPU_SYS_CACHE_SCID		23
#define NPU_MASTER0_ERROR_IRQ_STATUS	0x1010
#define NPU_MASTER0_WDOG_IRQ_STATUS	0x1030
#define FW_CTRL_STATUS_IPC_READY	BIT(0)
#define FW_CTRL_STATUS_LOG_READY	BIT(1)
#define FW_CTRL_STATUS_MAIN_THREAD_READY BIT(3)
#define FW_CTRL_STATUS_PWR_NOTIFY_DONE	BIT(16)
#define FW_CTRL_STATUS_PWR_NOTIFY_ERR	BIT(17)
#define HOST_CTRL_STATUS_IPC_ADDRESS_READY BIT(0)
/* NPU_CC registers used by the NPU driver itself (same block as the x1q-npucc provider; mapped, not claimed) */
#define NPU_CC_NPU_CPC_RSC_CTRL		0x11c8
#define Q6SS_RSC_BRINGUP_ACK_EN		BIT(0)
#define Q6SS_RSC_SHUTDOWN_ACK_EN	BIT(1)
#define NPU_CC_GENERAL_IRQ_OWNER0	0x6030
#define NPU_CC_GENERAL_IRQ_STATUS0	0x9050
#define NPU_CC_GENERAL_IRQ_ENABLE0	0x9058
#define NPU_CC_GENERAL_IRQ_CLEAR0	0x905c
#define RSC_SHUTDOWN_REQ		BIT(11)
#define RSC_BRINGUP_REQ			BIT(12)
#define APSS_SHARED_IPC_INTERRUPT_1	0x10
#define TCSR_NPU_CPC_PWR_ON		0x3700c
#define NPU_CPC_PWR_ON			BIT(0)
/* IPC (HFI queues in the TCM) */
#define IPC_MEM_OFFSET_FROM_SSTCM	0x18000
#define QUEUE_TBL_VERSION		0x87654321
#define TX_HDR_TYPE			0x01000000
#define RX_HDR_TYPE			0x00010000
enum { Q_CMD_HIGH, Q_APPS_EXEC, Q_DSP_EXEC, Q_APPS_RSP, Q_DSP_RSP, Q_LOG, NUM_Q };
static const u32 q_size[NUM_Q] = { 1024, 4096, 4096, 4096, 4096, 1024 };
#define NPU_IPC_CMD_LOOPBACK		0x00000008
#define NPU_IPC_CMD_NOTIFY_PWR		0x0000000b
#define NPU_IPC_MSG_LOOPBACK_DONE	0x00010005
#define NPU_POWER_POST_NOTIFY		2
#define IPC_BUF_LEN			4096

struct hfi_queue_tbl_header { u32 version, size, qhdr0_offset, qhdr_size, num_q, num_active_q; };
struct hfi_queue_header {
	u32 status, start_offset, type, q_size, pkt_size, pkt_drop_cnt, rx_wm, tx_wm;
	u32 rx_req, tx_req, rx_irq_status, tx_irq_status, read_idx, write_idx;
};
struct ipc_cmd_header { u32 size, cmd_type, trans_id, flags; };
struct ipc_msg_header { u32 size, msg_type, status, trans_id, flags; };

/* clocks in msm_npu's order (= DT clock-names); rates per power level from Samsung's kona-npu.dtsi / kona-v2.dtsi
 * (level 0 = min SVS ... level 4 = turbo; 0 = gate only, "exclude rate" clocks) */
static const struct { const char *name; bool reset; } npu_clks[] = {
	{ "xo_clk" }, { "npu_core_clk" }, { "cal_hm0_clk" }, { "cal_hm1_clk" }, { "cal_hm0_cdc_clk" }, { "cal_hm1_cdc_clk" },
	{ "axi_clk" }, { "ahb_clk" }, { "dma_clk" }, { "llm_clk" }, { "llm_xo_clk" }, { "llm_temp_clk", true },
	{ "llm_curr_clk", true }, { "dl_llm_clk" }, { "isense_clk" }, { "dpm_clk" }, { "dpm_xo_clk" }, { "dl_dpm_clk" },
	{ "rsc_xo_clk" }, { "dpm_temp_clk", true }, { "cal_hm0_dpm_ip_clk" }, { "cal_hm1_dpm_ip_clk" }, { "s2p_clk" },
	{ "bwmon_clk" }, { "cal_hm0_perf_cnt_clk" }, { "cal_hm1_perf_cnt_clk" }, { "bto_core_clk" }, { "dsp_core_clk_src" },
};
#define M 1000000UL
static const unsigned long npu_rates[5][28] = {	/* 0 where msm_npu excludes the clock from rate setting */
	{ 0, 100*M, 300*M, 300*M, 300*M, 300*M, 0, 0, 0, 100*M, 0, 50*M, 50*M, 100*M, 100*M, 100*M, 0, 0, 0, 0, 200*M, 200*M, 0, 0, 0, 0, 0, 300*M },
	{ 0, 200*M, 466*M, 466*M, 466*M, 466*M, 0, 0, 0, 200*M, 0, 50*M, 50*M, 200*M, 200*M, 200*M, 0, 0, 0, 0, 466*M, 466*M, 0, 0, 0, 0, 0, 400*M },
	{ 0, 333*M, 533*M, 533*M, 533*M, 533*M, 0, 0, 0, 214*M, 0, 50*M, 100*M, 214*M, 214*M, 214*M, 0, 0, 0, 0, 533*M, 533*M, 0, 0, 0, 0, 0, 500*M },
	{ 0, 428*M, 850*M, 850*M, 850*M, 850*M, 0, 0, 0, 300*M, 0, 100*M, 200*M, 300*M, 300*M, 300*M, 0, 0, 0, 0, 850*M, 850*M, 0, 0, 0, 0, 0, 660*M },
	{ 0, 500*M, 1000*M, 1000*M, 1000*M, 1000*M, 0, 0, 0, 300*M, 0, 100*M, 200*M, 300*M, 300*M, 300*M, 0, 0, 0, 0, 1000*M, 1000*M, 0, 0, 0, 0, 0, 800*M },
};
static const u32 npu_level_vreg[5] = { 1, 2, 3, 4, 6 };	/* enum npu_power_level sent to the firmware (LOWSVS..TURBO) */
static unsigned int pwrlevel;
static unsigned int ddr_mbps;
module_param(ddr_mbps, uint, 0644);
MODULE_PARM_DESC(ddr_mbps, "DDR bandwidth vote of the NPU in MB/s (0 = by power level: 2000..7600)");
static const unsigned int npu_ddr_mbps[5] = { 2000, 3000, 4500, 6000, 7600 };
module_param(pwrlevel, uint, 0644);
MODULE_PARM_DESC(pwrlevel, "NPU power level 0 (min SVS, default) .. 4 (turbo), applied when the NPU powers up");
/* msm_npu stops the firmware with NOTIFY_PWR(off) and lets the NPU power-collapse; the firmware then tells the cDSP's
 * NPU driver (HOST_DSP_CTRL_STATUS = GPR4, power up/down handshake). x1q-npu used to go straight to PAS shutdown, so
 * the cDSP never learnt that the NPU went down (suspected cause of the slow AIP after a stop, journal #137). */
static bool notify_off = true;
module_param(notify_off, bool, 0644);
MODULE_PARM_DESC(notify_off, "before stopping the firmware, send NOTIFY_PWR(off) and wait for the NPU to power-collapse (as msm_npu)");
#define NUM_CLKS ARRAY_SIZE(npu_clks)

enum { ST_OFF, ST_POWERED, ST_LOADED, ST_RUNNING };
/* DSP side of the IPC (cDSP <-> NPU directly, the host only watches): queue indices and request flags, the host/DSP
 * power handshake register and the CPC power state, sampled by debugfs dsptrace (journal #137) */
struct dspq_snap { u32 ew, er, etx, erx, rw, rr, rtx, rrx, gpr4, cpc, down, up, aw, ar, lw, irqs; };
/* GENERAL_NOTIFY messages from the firmware (DCVS activity hints, msm_npu update_dcvs_activity), last NOTES kept */
struct npu_note { u32 t_us, id, nparams, hdl, p0, p1; };
#define NOTES 16
struct dspq_ev { u32 t_us; struct dspq_snap s; };
#define DSPQ_MAX_EV 4096
static const char *const st_name[] = { "off", "powered", "fw-loaded", "running" };

struct x1q_npu {
	struct device *dev;
	void __iomem *tcm, *core, *cc, *apss, *tcsr;
	phys_addr_t tcm_phys;
	struct clk *clk[NUM_CLKS];
	struct reset_control *rst[NUM_CLKS];
	struct clk *gcc_axi, *gcc_dma;
	struct device *pd_gdsc, *pd_cx;
	struct icc_path *icc_ddr, *icc_cfg;
	struct qmp *qmp;
	struct llcc_slice_desc *llcc;
	phys_addr_t mem_phys; size_t mem_size; void *mem;
	int irq_ipc, irq_general, irq_err, irq_wdg;
	bool irq_on;
	bool pinned;		/* powered without firmware: never power off / unload (journal #135) */
	int state; u32 trans_id; unsigned int level; u32 hw_version;
	struct npu_stage2 *s2;
	u32 err_sts, wdg_sts;
	wait_queue_head_t wq; atomic_t ipc_irqs;
	atomic_t rsc_down, rsc_up;	/* general irq: RSC shutdown / bring-up requests of the NPU's Q6 */
	bool tracing;			/* debugfs dsptrace sampling the TCM: step_off refuses meanwhile */
	struct dspq_ev *trace; int ntrace; unsigned int trace_ms;
	struct npu_note notes[NOTES]; atomic_t nnotes; ktime_t t_boot; u32 trace_t0_us;
	struct mutex lock;
	struct dentry *dbg;
	char last[4][160];		/* result text per step (power, fw_load, boot, loopback) */
};

enum { R_POWER, R_FW, R_BOOT, R_LOOP };
static __printf(3, 4) void res(struct x1q_npu *n, int step, const char *fmt, ...)
{
	va_list ap; va_start(ap, fmt); vscnprintf(n->last[step], sizeof(n->last[step]), fmt, ap); va_end(ap);
	dev_info(n->dev, "%s\n", n->last[step]);
}

static u32 rd(struct x1q_npu *n, u32 off) { return readl(n->core + off); }
static void wr(struct x1q_npu *n, u32 off, u32 v) { writel(v, n->core + off); }
static u32 ccrd(struct x1q_npu *n, u32 off) { return readl(n->cc + off); }
static void ccwr(struct x1q_npu *n, u32 off, u32 v) { writel(v, n->cc + off); }

/* ---- IPC queues in the TCM (same layout and protocol as msm_npu npu_host_ipc.c) ---- */
static void tcm_write(struct x1q_npu *n, u32 off, const void *src, u32 len)
{
	const u32 *s = src; u32 i;
	for (i = 0; i < len / 4; i++) writel_relaxed(s[i], n->tcm + off + 4 * i);
	wmb();
}
static void tcm_read(struct x1q_npu *n, u32 off, void *dst, u32 len)
{
	u32 *d = dst, i;
	rmb();
	for (i = 0; i < len / 4; i++) d[i] = readl_relaxed(n->tcm + off + 4 * i);
}
#define QHDR(q) (IPC_MEM_OFFSET_FROM_SSTCM + sizeof(struct hfi_queue_tbl_header) + (q) * sizeof(struct hfi_queue_header))
#define QFIELD(q, f) (QHDR(q) + offsetof(struct hfi_queue_header, f))

static void ipc_init(struct x1q_npu *n)
{
	struct { struct hfi_queue_tbl_header t; struct hfi_queue_header q[NUM_Q]; } tbl = {};
	u32 off = sizeof(tbl), i;

	tbl.t = (struct hfi_queue_tbl_header){ QUEUE_TBL_VERSION, sizeof(tbl), sizeof(tbl.t), sizeof(tbl.q[0]), NUM_Q, NUM_Q };
	for (i = 0; i < NUM_Q; i++) {
		tbl.q[i] = (struct hfi_queue_header){ .status = 1, .start_offset = off, .type = i | TX_HDR_TYPE | RX_HDR_TYPE,
			.q_size = q_size[i], .rx_wm = 1, .tx_wm = 1, .rx_req = 1 };
		off += q_size[i];
	}
	tcm_write(n, IPC_MEM_OFFSET_FROM_SSTCM, &tbl, sizeof(tbl));
	wr(n, NPU_GPR2, (u32)(n->tcm_phys + IPC_MEM_OFFSET_FROM_SSTCM));
	wr(n, NPU_GPR1, rd(n, NPU_GPR1) | HOST_CTRL_STATUS_IPC_ADDRESS_READY);
}

static void raise_npu_irq(struct x1q_npu *n) { writel(0x40, n->apss + APSS_SHARED_IPC_INTERRUPT_1); }

static int ipc_write(struct x1q_npu *n, int q, const void *pkt)
{
	struct hfi_queue_header h; u32 size = *(const u32 *)pkt, space, widx, first;

	tcm_read(n, QHDR(q), &h, sizeof(h));
	if (!size || size % 4 || size >= h.q_size) return -EINVAL;
	space = h.write_idx >= h.read_idx ? h.q_size - (h.write_idx - h.read_idx) : h.read_idx - h.write_idx;
	if (space <= size) return -ENOSPC;
	first = min(size, h.q_size - h.write_idx);
	tcm_write(n, IPC_MEM_OFFSET_FROM_SSTCM + h.start_offset + h.write_idx, pkt, first);
	if (first < size) tcm_write(n, IPC_MEM_OFFSET_FROM_SSTCM + h.start_offset, (const u8 *)pkt + first, size - first);
	widx = (h.write_idx + size) % h.q_size;
	writel(0, n->tcm + QFIELD(q, tx_req));
	writel(widx, n->tcm + QFIELD(q, write_idx));
	wmb();
	if (readl(n->tcm + QFIELD(q, rx_req)) == 1) raise_npu_irq(n);
	return 0;
}

static int ipc_read(struct x1q_npu *n, int q, void *buf)	/* 0 = got one packet, -EAGAIN = empty */
{
	struct hfi_queue_header h; u32 size, first, ridx;

	tcm_read(n, QHDR(q), &h, sizeof(h));
	if (h.read_idx == h.write_idx) { writel(1, n->tcm + QFIELD(q, rx_req)); return -EAGAIN; }
	size = readl(n->tcm + IPC_MEM_OFFSET_FROM_SSTCM + h.start_offset + h.read_idx);
	if (!size || size > IPC_BUF_LEN || size % 4) return -EINVAL;
	first = min(size, h.q_size - h.read_idx);
	tcm_read(n, IPC_MEM_OFFSET_FROM_SSTCM + h.start_offset + h.read_idx, buf, first);
	if (first < size) tcm_read(n, IPC_MEM_OFFSET_FROM_SSTCM + h.start_offset, (u8 *)buf + first, size - first);
	ridx = (h.read_idx + size) % h.q_size;
	writel(ridx == h.write_idx ? 1 : 0, n->tcm + QFIELD(q, rx_req));
	writel(ridx, n->tcm + QFIELD(q, read_idx));
	wmb();
	if (h.tx_req == 1) raise_npu_irq(n);
	return 0;
}

static void dspq_snap(struct x1q_npu *n, struct dspq_snap *s)
{
	s->ew = readl(n->tcm + QFIELD(Q_DSP_EXEC, write_idx)); s->er = readl(n->tcm + QFIELD(Q_DSP_EXEC, read_idx));
	s->etx = readl(n->tcm + QFIELD(Q_DSP_EXEC, tx_req)); s->erx = readl(n->tcm + QFIELD(Q_DSP_EXEC, rx_req));
	s->rw = readl(n->tcm + QFIELD(Q_DSP_RSP, write_idx)); s->rr = readl(n->tcm + QFIELD(Q_DSP_RSP, read_idx));
	s->rtx = readl(n->tcm + QFIELD(Q_DSP_RSP, tx_req)); s->rrx = readl(n->tcm + QFIELD(Q_DSP_RSP, rx_req));
	s->gpr4 = rd(n, NPU_GPR4); s->cpc = readl(n->tcsr + TCSR_NPU_CPC_PWR_ON);
	s->down = atomic_read(&n->rsc_down); s->up = atomic_read(&n->rsc_up);
	s->aw = readl(n->tcm + QFIELD(Q_APPS_RSP, write_idx)); s->ar = readl(n->tcm + QFIELD(Q_APPS_RSP, read_idx));
	s->lw = readl(n->tcm + QFIELD(Q_LOG, write_idx)); s->irqs = atomic_read(&n->ipc_irqs);
}

/* ---- interrupts ---- */
static void npu2_kick(struct x1q_npu *n);
static irqreturn_t ipc_irq(int irq, void *p) { struct x1q_npu *n = p; atomic_inc(&n->ipc_irqs); wake_up(&n->wq); npu2_kick(n); return IRQ_HANDLED; }
static irqreturn_t general_irq(int irq, void *p)
{
	struct x1q_npu *n = p; u32 st = ccrd(n, NPU_CC_GENERAL_IRQ_STATUS0) & (RSC_SHUTDOWN_REQ | RSC_BRINGUP_REQ);
	u32 ack = ccrd(n, NPU_CC_NPU_CPC_RSC_CTRL);

	if (st & RSC_SHUTDOWN_REQ) { ack |= Q6SS_RSC_SHUTDOWN_ACK_EN; atomic_inc(&n->rsc_down); }
	if (st & RSC_BRINGUP_REQ) { ack |= Q6SS_RSC_BRINGUP_ACK_EN; atomic_inc(&n->rsc_up); }
	ccwr(n, NPU_CC_NPU_CPC_RSC_CTRL, ack);
	ccwr(n, NPU_CC_GENERAL_IRQ_CLEAR0, st);
	dev_dbg(n->dev, "general irq %x\n", st);
	return IRQ_HANDLED;
}
static irqreturn_t err_irq(int irq, void *p)
{
	struct x1q_npu *n = p; n->err_sts = rd(n, NPU_MASTER0_ERROR_IRQ_STATUS);
	dev_err(n->dev, "NPU error irq, status %08x, fw debug %08x\n", n->err_sts, rd(n, NPU_GPR13));
	disable_irq_nosync(irq); wake_up(&n->wq); return IRQ_HANDLED;
}
static irqreturn_t wdg_irq(int irq, void *p)
{
	struct x1q_npu *n = p; n->wdg_sts = rd(n, NPU_MASTER0_WDOG_IRQ_STATUS);
	dev_err(n->dev, "NPU watchdog bite, status %08x\n", n->wdg_sts);
	disable_irq_nosync(irq); wake_up(&n->wq); return IRQ_HANDLED;
}
static void irqs_enable(struct x1q_npu *n, bool on)
{
	u32 m = RSC_SHUTDOWN_REQ | RSC_BRINGUP_REQ;

	if (on == n->irq_on) return;
	if (on) {
		ccwr(n, NPU_CC_GENERAL_IRQ_CLEAR0, m);
		ccwr(n, NPU_CC_GENERAL_IRQ_OWNER0, ccrd(n, NPU_CC_GENERAL_IRQ_OWNER0) | m);
		ccwr(n, NPU_CC_GENERAL_IRQ_ENABLE0, ccrd(n, NPU_CC_GENERAL_IRQ_ENABLE0) | m);
		enable_irq(n->irq_ipc); enable_irq(n->irq_general); enable_irq(n->irq_err); enable_irq(n->irq_wdg);
	} else {
		disable_irq(n->irq_ipc); disable_irq(n->irq_general); disable_irq(n->irq_err); disable_irq(n->irq_wdg);
		ccwr(n, NPU_CC_GENERAL_IRQ_OWNER0, ccrd(n, NPU_CC_GENERAL_IRQ_OWNER0) & ~m);
		ccwr(n, NPU_CC_GENERAL_IRQ_ENABLE0, ccrd(n, NPU_CC_GENERAL_IRQ_ENABLE0) & ~m);
		ccwr(n, NPU_CC_GENERAL_IRQ_CLEAR0, m);
	}
	n->irq_on = on;
}

/* ---- power ---- */
static void set_pinned(struct x1q_npu *n, bool on)
{
	/* while the NPU is powered but has no firmware (state "powered"), powering it off reset the phone twice on
	 * 2026-12-05 (journal #135): hold a module reference in that state so rmmod cannot get there */
	if (on && !n->pinned) { n->pinned = true; __module_get(THIS_MODULE); }
	else if (!on && n->pinned) { n->pinned = false; module_put(THIS_MODULE); }
}

static void power_off(struct x1q_npu *n)
{
	int i;

	irqs_enable(n, false);
	if (n->llcc) { llcc_slice_deactivate(n->llcc); llcc_slice_putd(n->llcc); n->llcc = NULL; }
	/* no BCR asserts here: msm_npu does not reset the blocks on power-down, and 2026-12-05 on the device an rmmod
	 * of a powered x1q-npu (clocks off + BCR asserts) reset the phone (watchdog/PS_HOLD). The GDSC collapse below
	 * resets the domain anyway. */
	for (i = NUM_CLKS - 1; i >= 0; i--)
		clk_disable_unprepare(n->clk[i]);
	clk_disable_unprepare(n->gcc_dma); clk_disable_unprepare(n->gcc_axi);
	if (n->pd_gdsc) pm_runtime_put_sync(n->pd_gdsc);
	if (n->pd_cx) { dev_pm_genpd_set_performance_state(n->pd_cx, 0); pm_runtime_put_sync(n->pd_cx); }
	if (n->qmp) qmp_send(n->qmp, "{class: bcm, res: npu_on, val: 0}");
	icc_set_bw(n->icc_ddr, 0, 0); icc_set_bw(n->icc_cfg, 0, 0);
	n->state = ST_OFF;
}

#include "x1q-npucc-api.h"

static int step_power(struct x1q_npu *n)
{
	int i, ret; u32 v;

	if (n->state != ST_OFF) { res(n, R_POWER, "ok already %s", st_name[n->state]); return 0; }
	n->level = min(pwrlevel, 4U);
	x1q_npucc_reconfigure();		/* PLL settings are lost while the NPU is off (journal #136) */
	/* DDR bandwidth for the NPU (weights and activations stream from DDR). Was 100 MB/s: inference then waited on
	 * memory, 95..190 ms instead of 4..9 ms depending on what else ran (2026-12-05, journal #136). Per power level,
	 * or ddr_mbps if set. */
	ret = icc_set_bw(n->icc_ddr, MBps_to_icc(ddr_mbps ?: npu_ddr_mbps[n->level]), MBps_to_icc(ddr_mbps ?: npu_ddr_mbps[n->level]))
		?: icc_set_bw(n->icc_cfg, 1, 1);
	if (ret) { res(n, R_POWER, "error interconnect %d", ret); return ret; }
	if (n->qmp && (ret = qmp_send(n->qmp, "{class: bcm, res: npu_on, val: 1}")))
		dev_warn(n->dev, "AOP npu_on: %d\n", ret);
	ret = pm_runtime_resume_and_get(n->pd_cx);
	if (!ret) ret = dev_pm_genpd_set_performance_state(n->pd_cx, RPMH_REGULATOR_LEVEL_TURBO);
	if (ret) { res(n, R_POWER, "error CX power domain %d", ret); goto fail_cx; }
	ret = pm_runtime_resume_and_get(n->pd_gdsc);
	if (ret) { res(n, R_POWER, "error NPU core GDSC %d", ret); goto fail_gdsc; }
	ret = clk_prepare_enable(n->gcc_axi) ?: clk_prepare_enable(n->gcc_dma);
	if (ret) { res(n, R_POWER, "error GCC NPU clocks %d", ret); goto fail_gdsc; }
	for (i = 0; i < NUM_CLKS; i++) {
		if (n->rst[i] && (ret = reset_control_deassert(n->rst[i])))
			dev_warn(n->dev, "deassert %s: %d\n", npu_clks[i].name, ret);
		ret = clk_prepare_enable(n->clk[i]);
		if (ret) { res(n, R_POWER, "error enable %s %d", npu_clks[i].name, ret); goto fail_clk; }
		if (npu_rates[n->level][i] && clk_set_rate(n->clk[i], npu_rates[n->level][i]))
			dev_warn(n->dev, "set_rate %s %lu failed (kept %lu)\n", npu_clks[i].name, npu_rates[n->level][i], clk_get_rate(n->clk[i]));
	}
	{ char b[400]; int r = x1q_npucc_sync_hm(b, sizeof(b));	/* HM1's RCG, RCGs reset by the power-off (journal #139) */
	  dev_info(n->dev, "rcg sync %d: %s\n", r, b); }
	/* system cache (optional, as in msm_npu) */
	n->llcc = llcc_slice_getd(LLCC_NPU);
	if (IS_ERR_OR_NULL(n->llcc)) { n->llcc = NULL; dev_info(n->dev, "no LLCC slice for the NPU (optional)\n"); }
	else {
		v = (rd(n, NPU_CACHEMAP0_ATTR_IDn(0)) & ~NPU_CACHEMAP_SCID_MASK) | NPU_SYS_CACHE_SCID;
		for (i = 0; i < 5; i++) {
			wr(n, NPU_CACHEMAP0_ATTR_IDn(i), v); wr(n, NPU_CACHEMAP0_ATTR_METADATA_IDn(i), v);
			wr(n, NPU_CACHEMAP1_ATTR_IDn(i), v); wr(n, NPU_CACHEMAP1_ATTR_METADATA_IDn(i), v);
		}
		if (llcc_slice_activate(n->llcc)) { llcc_slice_putd(n->llcc); n->llcc = NULL; }
	}
	ccwr(n, NPU_CC_NPU_CPC_RSC_CTRL, 3);		/* RSC auto-ack (msm_npu does this before PIL) */
	wr(n, NPU_GPR0, 0); wr(n, NPU_GPR2, 0); wr(n, NPU_GPR3, 0);
	wr(n, NPU_GPR1, 0); rd(n, NPU_GPR1);		/* clock gating on, logging off, watchdog on */
	ipc_init(n);
	n->state = ST_POWERED; set_pinned(n, true);
	res(n, R_POWER, "ok level %u: core clk %lu Hz, cal_hm0 %lu Hz, dsp %lu Hz, llcc %s, GPR1 %08x",
	    n->level, clk_get_rate(n->clk[1]), clk_get_rate(n->clk[2]), clk_get_rate(n->clk[NUM_CLKS - 1]),
	    n->llcc ? "on" : "off", rd(n, NPU_GPR1));
	return 0;
fail_clk:
	while (--i >= 0) clk_disable_unprepare(n->clk[i]);
	clk_disable_unprepare(n->gcc_dma); clk_disable_unprepare(n->gcc_axi);
	pm_runtime_put_sync(n->pd_gdsc);
fail_gdsc:
	dev_pm_genpd_set_performance_state(n->pd_cx, 0); pm_runtime_put_sync(n->pd_cx);
fail_cx:
	if (n->qmp) qmp_send(n->qmp, "{class: bcm, res: npu_on, val: 0}");
	icc_set_bw(n->icc_ddr, 0, 0); icc_set_bw(n->icc_cfg, 0, 0);
	return ret;
}

static int step_fw(struct x1q_npu *n)
{
	const struct firmware *fw; const char *name = "qcom/sm8250/Samsung/x1q/npu.mbn"; phys_addr_t reloc; int ret;

	if (n->state >= ST_LOADED) { res(n, R_FW, "ok already %s", st_name[n->state]); return 0; }
	of_property_read_string(n->dev->of_node, "firmware-name", &name);
	/* the firmware first, the power after: powering the NPU and then removing the module without firmware
	 * (state "powered") reset the phone twice on 2026-12-05 (journal #135); a missing file must not get there */
	ret = request_firmware(&fw, name, n->dev);
	if (ret) { res(n, R_FW, "error request_firmware %s %d (NPU not powered)", name, ret); return ret; }
	if (n->state == ST_OFF && (ret = step_power(n))) { release_firmware(fw); return ret; }
	/* Samsung's TZ answers "not supported" even for the cDSP (PAS 18), which then loads and runs (x1q-pas-probe,
	 * 2026-12-05): informational only */
	if (!qcom_scm_pas_supported(NPU_PAS_ID)) dev_info(n->dev, "TZ says PAS %d not supported (ignored, as for the cDSP)\n", NPU_PAS_ID);
	ret = qcom_mdt_load(n->dev, fw, name, NPU_PAS_ID, n->mem, n->mem_phys, n->mem_size, &reloc);
	release_firmware(fw);
	if (!ret) ret = qcom_scm_pas_auth_and_reset(NPU_PAS_ID);
	if (ret) {
		/* powered without running firmware: twice on 2026-12-05 powering off from here reset the phone. Keep it
		 * powered and the module loaded until the next reboot. */
		res(n, R_FW, "error loading/authenticating the firmware %d: NPU stays powered, x1q-npu cannot be unloaded until reboot", ret);
		return ret;
	}
	n->state = ST_LOADED; set_pinned(n, false);
	res(n, R_FW, "ok %s at %pa (%zu bytes region), auth_and_reset done", name, &reloc, n->mem_size);
	return 0;
}

static int step_boot(struct x1q_npu *n)
{
	struct { struct ipc_cmd_header h; u32 pwr_level, notify_type; } pkt;
	u32 v; int ret;

	if (n->state < ST_LOADED && (ret = step_fw(n))) return ret;
	if (n->state == ST_RUNNING) { res(n, R_BOOT, "ok already running"); return 0; }
	ret = readl_poll_timeout(n->core + NPU_GPR0, v, v & FW_CTRL_STATUS_MAIN_THREAD_READY, 10000, 15000000);
	if (ret) { res(n, R_BOOT, "error main thread not ready after 15 s: FW_CTRL_STATUS %08x GPR13 %08x TCSR CPC %08x",
			v, rd(n, NPU_GPR13), readl(n->tcsr + TCSR_NPU_CPC_PWR_ON)); return ret; }
	irqs_enable(n, true);
	pkt.h = (struct ipc_cmd_header){ sizeof(pkt), NPU_IPC_CMD_NOTIFY_PWR, ++n->trans_id, 0 };
	pkt.pwr_level = npu_level_vreg[n->level]; pkt.notify_type = NPU_POWER_POST_NOTIFY;
	ret = ipc_write(n, Q_CMD_HIGH, &pkt);
	if (ret) { res(n, R_BOOT, "error NOTIFY_PWR write %d", ret); return ret; }
	ret = readl_poll_timeout(n->core + NPU_GPR0, v, v & (FW_CTRL_STATUS_PWR_NOTIFY_DONE | FW_CTRL_STATUS_PWR_NOTIFY_ERR), 1000, 5000000);
	if (ret || (v & FW_CTRL_STATUS_PWR_NOTIFY_ERR)) {
		res(n, R_BOOT, "error NOTIFY_PWR %s: FW_CTRL_STATUS %08x", ret ? "timeout" : "error bit", v); return ret ?: -EIO; }
	n->state = ST_RUNNING;
	res(n, R_BOOT, "ok firmware running: FW_CTRL_STATUS %08x (ipc %d, log %d, main %d)", v,
	    !!(v & FW_CTRL_STATUS_IPC_READY), !!(v & FW_CTRL_STATUS_LOG_READY), !!(v & FW_CTRL_STATUS_MAIN_THREAD_READY));
	return 0;
}

static int step_loopback(struct x1q_npu *n);
static void step_off(struct x1q_npu *n);
#include "x1q-npu-dev.inc.c"

static int step_loopback(struct x1q_npu *n)
{
	struct { struct ipc_cmd_header h; u32 param; } cmd; struct npu_cmd *c; int ret;

	if (n->state < ST_RUNNING && (ret = step_boot(n))) return ret;
	c = cmd_new(n, NPU_IPC_CMD_LOOPBACK); if (!c) return -ENOMEM;
	cmd.h = (struct ipc_cmd_header){ sizeof(cmd), NPU_IPC_CMD_LOOPBACK, c->trans_id, 0 }; cmd.param = 15;
	mutex_unlock(&n->lock);				/* the answer arrives in the rx work, which does not take n->lock */
	ret = npu2_send(n, Q_APPS_EXEC, &cmd) ?: cmd_wait(n, c, "loopback");
	mutex_lock(&n->lock);
	if (!ret) res(n, R_LOOP, "ok LOOPBACK_DONE trans %u status %d param %u (%d ipc irqs)", c->trans_id, c->status, c->net_hdl, atomic_read(&n->ipc_irqs));
	else res(n, R_LOOP, "error %d (status %d, FW_CTRL_STATUS %08x, %d ipc irqs, err %08x wdg %08x)", ret, c->status, rd(n, NPU_GPR0),
		 atomic_read(&n->ipc_irqs), n->err_sts, n->wdg_sts);
	cmd_free(n, c); return ret;
}

/* msm_npu disable_fw_nolock(): NOTIFY_PWR(off, pre), then the NPU's Q6 power-collapses (RSC shutdown, auto-ack) and
 * TCSR_NPU_CPC_PWR_ON clears. Failures only warn: the PAS shutdown that follows stops the firmware anyway. */
static void notify_fw_off(struct x1q_npu *n)
{
	struct { struct ipc_cmd_header h; u32 pwr_level, notify_type; } pkt;
	u32 g4 = rd(n, NPU_GPR4), v, cpc; int ret, down = atomic_read(&n->rsc_down);

	wr(n, NPU_GPR0, rd(n, NPU_GPR0) & ~(FW_CTRL_STATUS_PWR_NOTIFY_DONE | FW_CTRL_STATUS_PWR_NOTIFY_ERR)); rd(n, NPU_GPR0);
	ccwr(n, NPU_CC_NPU_CPC_RSC_CTRL, 3);		/* auto-ack for the warm shutdown, as msm_npu */
	pkt.h = (struct ipc_cmd_header){ sizeof(pkt), NPU_IPC_CMD_NOTIFY_PWR, ++n->trans_id, 0 };
	pkt.pwr_level = 0xffffffff; pkt.notify_type = 1;	/* NPU_PWRLEVEL_OFF, NPU_POWER_PRE_NOTIFY */
	if (n->s2) mutex_lock(&n->s2->ipc_lock);
	ret = ipc_write(n, Q_CMD_HIGH, &pkt);
	if (n->s2) mutex_unlock(&n->s2->ipc_lock);
	if (ret) { dev_warn(n->dev, "off: NOTIFY_PWR(off) write %d\n", ret); return; }
	ret = readl_poll_timeout(n->core + NPU_GPR0, v, v & (FW_CTRL_STATUS_PWR_NOTIFY_DONE | FW_CTRL_STATUS_PWR_NOTIFY_ERR), 1000, 5000000);
	if (ret || (v & FW_CTRL_STATUS_PWR_NOTIFY_ERR)) {
		dev_warn(n->dev, "off: NOTIFY_PWR(off) %s, FW_CTRL_STATUS %08x\n", ret ? "timeout" : "error bit", v); return; }
	ret = readl_poll_timeout(n->tcsr + TCSR_NPU_CPC_PWR_ON, cpc, !(cpc & NPU_CPC_PWR_ON), 1000, 5000000);
	dev_info(n->dev, "off: NOTIFY_PWR(off) done, CPC %s (%08x), GPR4 %08x -> %08x, rsc shutdown irqs +%d\n",
		 ret ? "still on after 5 s" : "off", cpc, g4, rd(n, NPU_GPR4), atomic_read(&n->rsc_down) - down);
}

static void step_off(struct x1q_npu *n)
{
	if (n->s2 && n->s2->clients) { dev_warn(n->dev, "off: %d clients have /dev/msm_npu open\n", n->s2->clients); return; }
	if (n->state == ST_POWERED) { dev_warn(n->dev, "off: powered without firmware, left on (reboot to clear)\n"); return; }
	if (n->tracing) { dev_warn(n->dev, "off: dsptrace running, left on\n"); return; }
	if (n->state == ST_RUNNING && notify_off) notify_fw_off(n);
	if (n->state >= ST_LOADED) { int r = qcom_scm_pas_shutdown(NPU_PAS_ID); if (r) dev_warn(n->dev, "pas shutdown %d\n", r); }
	if (n->state >= ST_POWERED) power_off(n);
}

/* ---- debugfs ---- */
static int dbg_show(struct seq_file *s, void *unused)
{
	struct x1q_npu *n = s->private; const char *f = (const char *)s->file->f_path.dentry->d_name.name;
	int r = !strcmp(f, "power") ? R_POWER : !strcmp(f, "fw_load") ? R_FW : !strcmp(f, "boot") ? R_BOOT : R_LOOP;

	mutex_lock(&n->lock);
	if (!strcmp(f, "status")) {
		seq_printf(s, "state %s FW_CTRL_STATUS %08x HOST_CTRL_STATUS %08x err %08x wdg %08x ipc_irqs %d rsc down/up %d/%d\n",
			   st_name[n->state], n->state ? rd(n, NPU_GPR0) : 0, n->state ? rd(n, NPU_GPR1) : 0,
			   n->err_sts, n->wdg_sts, atomic_read(&n->ipc_irqs), atomic_read(&n->rsc_down), atomic_read(&n->rsc_up));
		if (n->state >= ST_RUNNING) {
			struct dspq_snap q; dspq_snap(n, &q);
			/* not the NPU_MASTERn_IPC_IRQ_* registers (0x1000/0x2000 pages): msm_npu never reads them, and the
			 * first build that did reset the phone right after an AIP inference (journal #139) */
			seq_printf(s, "dsp: GPR4 %08x CPC %08x\n"
				   "dsp queues: exec w %u r %u tx_req %u rx_req %u | rsp w %u r %u tx_req %u rx_req %u\n",
				   q.gpr4, q.cpc, q.ew, q.er, q.etx, q.erx, q.rw, q.rr, q.rtx, q.rrx);
		}
		{ int i, c = atomic_read(&n->nnotes);
		  seq_printf(s, "general notify: %d (last %d: t_ms id nparams hdl p0 p1)\n", c, min(c, NOTES));
		  for (i = max(0, c - NOTES); i < c; i++) { struct npu_note *e = &n->notes[i % NOTES];
			seq_printf(s, "  %u.%03u %x %u %x %u %u\n", e->t_us / 1000000, e->t_us / 1000 % 1000, e->id, e->nparams, e->hdl, e->p0, e->p1); } }
	} else if (!strcmp(f, "dsptrace")) {
		int i;
		if (n->tracing) seq_puts(s, "running\n");
		else if (!n->trace) seq_puts(s, "not run (write a duration in ms, 10..10000, then run an AIP inference)\n");
		else {
			seq_printf(s, "%d changes in %u ms (t_us: exec w/r tx/rx | rsp w/r tx/rx | GPR4 CPC | rsc down/up | apps_rsp w/r log_w host_irqs), start %u.%03u s\n", n->ntrace, n->trace_ms,
				   n->trace_t0_us / 1000000, n->trace_t0_us / 1000 % 1000);
			for (i = 0; i < n->ntrace; i++) {
				struct dspq_snap *q = &n->trace[i].s;
				seq_printf(s, "%8u exec %u/%u %u/%u | rsp %u/%u %u/%u | %08x %u | %u/%u | %u/%u %u %u\n", n->trace[i].t_us,
					   q->ew, q->er, q->etx, q->erx, q->rw, q->rr, q->rtx, q->rrx, q->gpr4, q->cpc & 1, q->down, q->up,
					   q->aw, q->ar, q->lw, q->irqs);
			}
		}
	} else
		seq_printf(s, "%s\n", n->last[r][0] ? n->last[r] : "not run");
	mutex_unlock(&n->lock);
	return 0;
}
static int dbg_open(struct inode *i, struct file *f) { return single_open(f, dbg_show, i->i_private); }

/* sample the DSP-side queues every ~50..100 us for ms milliseconds, keep the changes (debugfs dsptrace, journal #137).
 * Read-only TCM/register accesses; the NPU stays powered because step_off refuses while tracing. */
static int dsptrace_run(struct x1q_npu *n, unsigned int ms)
{
	struct dspq_ev *ev; struct dspq_snap prev, cur; ktime_t t0; int cnt = 0; s64 us;

	ev = kvcalloc(DSPQ_MAX_EV, sizeof(*ev), GFP_KERNEL);
	if (!ev) return -ENOMEM;
	mutex_lock(&n->lock);
	if (n->state != ST_RUNNING || n->tracing) { mutex_unlock(&n->lock); kvfree(ev); return -EBUSY; }
	n->tracing = true; kvfree(n->trace); n->trace = NULL; n->ntrace = 0;
	mutex_unlock(&n->lock);
	t0 = ktime_get(); n->trace_t0_us = ktime_us_delta(t0, n->t_boot); dspq_snap(n, &prev); ev[cnt].t_us = 0; ev[cnt++].s = prev;
	while ((us = ktime_us_delta(ktime_get(), t0)) < (s64)ms * 1000 && cnt < DSPQ_MAX_EV) {
		usleep_range(50, 100);
		dspq_snap(n, &cur);
		if (memcmp(&cur, &prev, sizeof(cur))) { ev[cnt].t_us = ktime_us_delta(ktime_get(), t0); ev[cnt++].s = cur; prev = cur; }
		if (fatal_signal_pending(current)) break;
	}
	mutex_lock(&n->lock);
	n->trace = ev; n->ntrace = cnt; n->trace_ms = ms; n->tracing = false;
	mutex_unlock(&n->lock);
	return 0;
}
static ssize_t dbg_write(struct file *f, const char __user *u, size_t len, loff_t *pos)
{
	struct x1q_npu *n = ((struct seq_file *)f->private_data)->private; const char *name = (const char *)f->f_path.dentry->d_name.name;

	if (!strcmp(name, "dsptrace")) {
		unsigned int ms; int ret = kstrtouint_from_user(u, len, 0, &ms);
		if (ret) return ret;
		ret = dsptrace_run(n, clamp(ms, 10U, 10000U));
		return ret ?: len;
	}
	mutex_lock(&n->lock);
	if (!strcmp(name, "power")) step_power(n);
	else if (!strcmp(name, "fw_load")) step_fw(n);
	else if (!strcmp(name, "boot")) step_boot(n);
	else if (!strcmp(name, "loopback")) step_loopback(n);
	else if (!strcmp(name, "off")) step_off(n);
	mutex_unlock(&n->lock);
	return len;
}
static const struct file_operations dbg_fops = {
	.owner = THIS_MODULE, .open = dbg_open, .read = seq_read, .write = dbg_write, .llseek = seq_lseek, .release = single_release,
};

static void *map(struct x1q_npu *n, const char *name, phys_addr_t *phys)
{
	struct resource *r = platform_get_resource_byname(to_platform_device(n->dev), IORESOURCE_MEM, name);
	if (!r) return IOMEM_ERR_PTR(-EINVAL);
	if (phys) *phys = r->start;
	/* not devm_ioremap_resource: "cc", "tcsr" and the 0x98xxxxx area are shared with other nodes */
	return devm_ioremap(n->dev, r->start, resource_size(r)) ?: IOMEM_ERR_PTR(-ENOMEM);
}

static int x1q_npu_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev; struct x1q_npu *n; struct resource mem; int i, ret;
	static const char *const files[] = { "power", "fw_load", "boot", "loopback", "off", "status", "dsptrace" };

	n = devm_kzalloc(dev, sizeof(*n), GFP_KERNEL);
	if (!n) return -ENOMEM;
	n->dev = dev; mutex_init(&n->lock); init_waitqueue_head(&n->wq); n->t_boot = ktime_get();
	n->tcm = map(n, "tcm", &n->tcm_phys); n->core = map(n, "core", NULL); n->cc = map(n, "cc", NULL);
	n->apss = map(n, "apss_shared", NULL); n->tcsr = map(n, "tcsr", NULL);
	if (IS_ERR(n->tcm) || IS_ERR(n->core) || IS_ERR(n->cc) || IS_ERR(n->apss) || IS_ERR(n->tcsr))
		return dev_err_probe(dev, -EINVAL, "register blocks (tcm, core, cc, apss_shared, tcsr)\n");
	for (i = 0; i < NUM_CLKS; i++) {
		n->clk[i] = devm_clk_get(dev, npu_clks[i].name);
		if (IS_ERR(n->clk[i])) return dev_err_probe(dev, PTR_ERR(n->clk[i]), "clock %s\n", npu_clks[i].name);
		if (npu_clks[i].reset) {
			n->rst[i] = devm_reset_control_get_optional_exclusive(dev, npu_clks[i].name);
			if (IS_ERR(n->rst[i])) return dev_err_probe(dev, PTR_ERR(n->rst[i]), "reset %s\n", npu_clks[i].name);
		}
	}
	n->gcc_axi = devm_clk_get_optional(dev, "gcc_axi"); n->gcc_dma = devm_clk_get_optional(dev, "gcc_dma");
	if (IS_ERR(n->gcc_axi) || IS_ERR(n->gcc_dma)) return dev_err_probe(dev, -EINVAL, "gcc clocks\n");
	n->pd_cx = dev_pm_domain_attach_by_name(dev, "cx");
	if (IS_ERR_OR_NULL(n->pd_cx)) return dev_err_probe(dev, n->pd_cx ? PTR_ERR(n->pd_cx) : -ENODEV, "power domain cx\n");
	n->pd_gdsc = dev_pm_domain_attach_by_name(dev, "gdsc");
	if (IS_ERR_OR_NULL(n->pd_gdsc)) { ret = n->pd_gdsc ? PTR_ERR(n->pd_gdsc) : -ENODEV; goto err_pd; }
	n->icc_ddr = devm_of_icc_get(dev, "npu-ddr"); n->icc_cfg = devm_of_icc_get(dev, "cpu-cfg");
	if (IS_ERR(n->icc_ddr) || IS_ERR(n->icc_cfg)) { ret = dev_err_probe(dev, -EPROBE_DEFER, "interconnects\n"); goto err_pd2; }
	n->qmp = qmp_get(dev);
	if (IS_ERR(n->qmp)) { if (PTR_ERR(n->qmp) == -EPROBE_DEFER) { ret = -EPROBE_DEFER; goto err_pd2; } n->qmp = NULL; }
	ret = of_reserved_mem_region_to_resource(dev->of_node, 0, &mem);
	if (ret) { dev_err(dev, "memory-region: %d\n", ret); goto err_qmp; }
	n->mem_phys = mem.start; n->mem_size = resource_size(&mem);
	n->mem = devm_ioremap_wc(dev, n->mem_phys, n->mem_size);
	if (!n->mem) { ret = -ENOMEM; goto err_qmp; }
	n->irq_ipc = platform_get_irq_byname(pdev, "ipc_irq"); n->irq_general = platform_get_irq_byname(pdev, "general_irq");
	n->irq_err = platform_get_irq_byname(pdev, "error_irq"); n->irq_wdg = platform_get_irq_byname(pdev, "wdg_bite_irq");
	if (n->irq_ipc < 0 || n->irq_general < 0 || n->irq_err < 0 || n->irq_wdg < 0) { ret = -EINVAL; goto err_qmp; }
	ret = devm_request_irq(dev, n->irq_ipc, ipc_irq, IRQF_NO_AUTOEN, "x1q-npu-ipc", n) ?:
	      devm_request_threaded_irq(dev, n->irq_general, NULL, general_irq, IRQF_ONESHOT | IRQF_NO_AUTOEN, "x1q-npu-general", n) ?:
	      devm_request_threaded_irq(dev, n->irq_err, NULL, err_irq, IRQF_ONESHOT | IRQF_NO_AUTOEN, "x1q-npu-error", n) ?:
	      devm_request_threaded_irq(dev, n->irq_wdg, NULL, wdg_irq, IRQF_ONESHOT | IRQF_NO_AUTOEN, "x1q-npu-wdog", n);
	if (ret) goto err_qmp;
	platform_set_drvdata(pdev, n);
	n->dbg = debugfs_create_dir("x1q-npu", NULL);
	for (i = 0; i < ARRAY_SIZE(files); i++) debugfs_create_file(files[i], 0600, n->dbg, n, &dbg_fops);
	ret = npu2_init(n);
	if (ret) dev_warn(dev, "/dev/msm_npu not registered: %d\n", ret);
	dev_info(dev, "x1q-npu ready (firmware region %pa, %zu bytes); nothing powered until a debugfs step\n", &n->mem_phys, n->mem_size);
	return 0;
err_qmp:
	if (n->qmp) qmp_put(n->qmp);
err_pd2:
	dev_pm_domain_detach(n->pd_gdsc, false);
err_pd:
	dev_pm_domain_detach(n->pd_cx, false);
	return ret;
}

static void x1q_npu_remove(struct platform_device *pdev)
{
	struct x1q_npu *n = platform_get_drvdata(pdev);

	npu2_exit(n);
	debugfs_remove_recursive(n->dbg);
	mutex_lock(&n->lock); step_off(n); mutex_unlock(&n->lock);
	kvfree(n->trace);
	if (n->qmp) qmp_put(n->qmp);
	dev_pm_domain_detach(n->pd_gdsc, false); dev_pm_domain_detach(n->pd_cx, false);
}

static const struct of_device_id x1q_npu_match[] = { { .compatible = "x1q,sm8250-npu" }, { } };
MODULE_DEVICE_TABLE(of, x1q_npu_match);
static struct platform_driver x1q_npu_driver = {
	.probe = x1q_npu_probe, .remove = x1q_npu_remove,
	.driver = { .name = "x1q-npu", .of_match_table = x1q_npu_match },
};
module_platform_driver(x1q_npu_driver);
MODULE_DESCRIPTION("SC-51A (SM8250) NPU: bring-up (debugfs) and /dev/msm_npu for the stock user space");
MODULE_IMPORT_NS("DMA_BUF");
MODULE_LICENSE("GPL");
