// SPDX-License-Identifier: GPL-2.0-only
/*
 * SC-51A (SM8250) CVP ("computer vision processor", EVA) bring-up driver, out-of-tree module x1q-cvp
 * (Claude, 2026-12-05, docs/accel-bringup.md). Written for mainline 7.2 after reading Samsung's SM8250 kernel
 * drivers/media/platform/msm/cvp (msm_cvp, GPL-2.0, Copyright (c) 2018-2020 The Linux Foundation;
 * github.com/jesec/android_kernel_samsung_sm8250 b9c0ceb): register map, power sequence, HFI queues and the
 * SYS_INIT handshake follow that driver; the code is new.
 *
 * Stage 1: debugfs /sys/kernel/debug/x1q-cvp/{power,fw_load,boot,sys_init,off,status} (write 1, read the result):
 *   power     interconnects, MMCX at TURBO, MVS1C + MVS1 GDSCs, AXI/core resets, GCC_VIDEO_AXI1 + MVS1C + MVS1 clocks
 *             (MVS1 core branch has no mainline clock: its CBCR in VIDEO_CC is toggled directly), wrapper registers
 *   fw_load   cvpss.mbn -> qcom_mdt_load (PAS 26) into cvp_mem -> auth_and_reset; content-protection ranges via
 *             qcom_scm_mem_protect_video_var (the same TZ call as venus, CVP's ranges from Samsung's DT)
 *   boot      HFI queue table (cmd/msg/debug) + SFR in DMA memory (SMMU, below 2 GB), registers, CTRL_INIT ->
 *             CTRL_STATUS init bit
 *   sys_init  HFI_CMD_SYS_INIT -> wait for HFI_MSG_SYS_INIT_DONE in the message queue; reads the firmware version
 * Not yet: sessions, buffers, the v4l2-private uapi for the stock libcvp2 (stage 2), the cDSP CVP path.
 */
#include <linux/clk.h>
#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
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
#include <linux/soc/qcom/mdt_loader.h>
#include <dt-bindings/power/qcom,rpmhpd.h>

#define CVP_PAS_ID			26
#define CPU_BASE			0xa0000
#define CPU_CS_A2HSOFTINTCLR		(CPU_BASE + 0x1c)
#define CPU_CS_SCIACMD			(CPU_BASE + 0x48)	/* CTRL_INIT */
#define CPU_CS_SCIACMDARG0		(CPU_BASE + 0x4c)	/* CTRL_STATUS */
#define CPU_CS_SCIACMDARG1		(CPU_BASE + 0x50)	/* QTBL_INFO */
#define CPU_CS_SCIACMDARG2		(CPU_BASE + 0x54)	/* QTBL_ADDR */
#define CPU_CS_SCIACMDARG3		(CPU_BASE + 0x58)	/* VERSION_INFO */
#define CPU_CS_SCIBCMD			(CPU_BASE + 0x5c)	/* SFR_ADDR */
#define CPU_CS_SCIBCMDARG0		(CPU_BASE + 0x60)	/* MMAP_ADDR */
#define CPU_CS_SCIBARG1			(CPU_BASE + 0x64)	/* UC_REGION_ADDR */
#define CPU_CS_SCIBARG2			(CPU_BASE + 0x68)	/* UC_REGION_SIZE */
#define CPU_CS_H2XSOFTINTEN		(CPU_BASE + 0x148)
#define CPU_CS_H2ASOFTINT		(CPU_BASE + 0x150)
#define CPU_CS_X2RPMH			(CPU_BASE + 0x168)
#define CTRL_INIT_STATUS		BIT(0)
#define CTRL_ERROR_STATUS_M		0xfe
#define WRAPPER_BASE			0xb0000
#define WRAPPER_INTR_STATUS		(WRAPPER_BASE + 0x0c)
#define WRAPPER_INTR_MASK		(WRAPPER_BASE + 0x10)
#define WRAPPER_INTR_CLEAR		(WRAPPER_BASE + 0x14)
#define WRAPPER_CPU_CLOCK_CONFIG	(WRAPPER_BASE + 0x50)
#define WRAPPER_PRESET_88		(WRAPPER_BASE + 0x88)	/* Samsung DT qcom,reg-presets <0xB0088 0x0> */
#define INTR_A2H			BIT(2)
#define INTR_A2HWD			BIT(3)
#define INTR_FATAL			(0x40 | 0x20 | INTR_A2HWD)
#define VIDEOCC_MVS1_CBCR		0xdb4	/* video_cc_mvs1_clk (core), not in mainline videocc-sm8250 */
/* HFI */
#define HFI_CMD_SYS_INIT		0x10001
#define HFI_MSG_SYS_INIT_DONE		0x20001
#define NUMQ				3
#define Q_SIZE				(1024 * 50 * 16)		/* CVP_IFACEQ_QUEUE_SIZE */
#define QHDR_DEFAULT			0x01010000
#define SFR_SIZE			SZ_4K
struct qtbl_hdr { u32 version, size, qhdr0_offset, qhdr_size, num_q, num_active_q; u64 device_addr; char name[256]; };
struct q_hdr { u32 status, start_addr, type, q_size, pkt_size, pkt_drop_cnt, rx_wm, tx_wm, rx_req, tx_req,
	rx_irq_status, tx_irq_status, read_idx, write_idx; };
#define TBL_SIZE			(sizeof(struct qtbl_hdr) + NUMQ * sizeof(struct q_hdr))
#define QMEM_SIZE			ALIGN(TBL_SIZE + NUMQ * Q_SIZE, SZ_4K)
/* msm_cvp SHARED_QSIZE: the UC region is 16 MB (queues, SFR, QDSS carved from it); a 3 MB region was refused with
 * CTRL_STATUS 0x4 "invalid UC region" (2026-12-05 on the device) */
#define UC_SIZE				SZ_16M

enum { ST_OFF, ST_POWERED, ST_LOADED, ST_BOOTED, ST_INIT };
static const char *const st_name[] = { "off", "powered", "fw-loaded", "booted", "sys-init-done" };
enum { R_POWER, R_FW, R_BOOT, R_SYS };

struct x1q_cvp {
	struct device *dev; void __iomem *base, *videocc;
	struct clk *axi, *cvp, *core_src; struct reset_control *rst_axi, *rst_core;
	struct device *pd_cvp, *pd_core, *pd_mmcx; struct icc_path *icc_cfg, *icc_mem;
	phys_addr_t mem_phys; size_t mem_size; void *mem;
	void *q; dma_addr_t q_dma; void *sfr; dma_addr_t sfr_dma;
	int irq; atomic_t irqs; wait_queue_head_t wq; u32 intr;
	int state; u32 fw_version; struct mutex lock; struct dentry *dbg; char last[4][200];
};

static __printf(3, 4) void res(struct x1q_cvp *c, int s, const char *fmt, ...)
{ va_list ap; va_start(ap, fmt); vscnprintf(c->last[s], sizeof(c->last[s]), fmt, ap); va_end(ap); dev_info(c->dev, "%s\n", c->last[s]); }
static u32 rd(struct x1q_cvp *c, u32 o) { return readl(c->base + o); }
static void wr(struct x1q_cvp *c, u32 o, u32 v) { writel(v, c->base + o); }

static irqreturn_t cvp_irq(int irq, void *p)
{
	struct x1q_cvp *c = p; u32 s = rd(c, WRAPPER_INTR_STATUS);
	c->intr |= s; wr(c, CPU_CS_A2HSOFTINTCLR, 1); wr(c, WRAPPER_INTR_CLEAR, s);
	if (s & INTR_FATAL) dev_err(c->dev, "CVP fatal interrupt %08x (watchdog/NOC)\n", s);
	atomic_inc(&c->irqs); wake_up(&c->wq); return IRQ_HANDLED;
}

static void power_off(struct x1q_cvp *c)
{
	if (c->irq > 0) disable_irq(c->irq);
	writel(readl(c->videocc + VIDEOCC_MVS1_CBCR) & ~BIT(0), c->videocc + VIDEOCC_MVS1_CBCR);
	clk_disable_unprepare(c->cvp); clk_disable_unprepare(c->axi);
	pm_runtime_put_sync(c->pd_core); pm_runtime_put_sync(c->pd_cvp);
	dev_pm_genpd_set_performance_state(c->pd_mmcx, 0); pm_runtime_put_sync(c->pd_mmcx);
	icc_set_bw(c->icc_cfg, 0, 0); icc_set_bw(c->icc_mem, 0, 0);
	c->state = ST_OFF;
}

static int step_power(struct x1q_cvp *c)
{
	u32 v; int ret;
	if (c->state != ST_OFF) { res(c, R_POWER, "ok already %s", st_name[c->state]); return 0; }
	ret = icc_set_bw(c->icc_cfg, kBps_to_icc(1000), kBps_to_icc(1000)) ?: icc_set_bw(c->icc_mem, kBps_to_icc(1000), kBps_to_icc(6533000));
	if (ret) { res(c, R_POWER, "error interconnect %d", ret); return ret; }
	ret = pm_runtime_resume_and_get(c->pd_mmcx) ?: dev_pm_genpd_set_performance_state(c->pd_mmcx, RPMH_REGULATOR_LEVEL_TURBO);
	if (ret) { res(c, R_POWER, "error MMCX %d", ret); return ret; }
	ret = pm_runtime_resume_and_get(c->pd_cvp) ?: pm_runtime_resume_and_get(c->pd_core);
	if (ret) { res(c, R_POWER, "error MVS1C/MVS1 GDSC %d", ret); return ret; }
	/* msm_cvp reset_ahb2axi_bridge: assert, wait, deassert (with the clocks still off) */
	reset_control_assert(c->rst_axi); reset_control_assert(c->rst_core); usleep_range(150, 200);
	reset_control_deassert(c->rst_core); reset_control_deassert(c->rst_axi);
	ret = clk_prepare_enable(c->axi) ?: clk_prepare_enable(c->cvp);
	if (ret) { res(c, R_POWER, "error clocks %d", ret); return ret; }
	if (clk_set_rate(c->core_src, 366000000)) dev_warn(c->dev, "MVS1 rate: kept %lu\n", clk_get_rate(c->core_src));
	writel(readl(c->videocc + VIDEOCC_MVS1_CBCR) | BIT(0), c->videocc + VIDEOCC_MVS1_CBCR);
	ret = readl_poll_timeout(c->videocc + VIDEOCC_MVS1_CBCR, v, !(v & BIT(31)), 10, 2000);	/* CLK_OFF bit */
	if (ret) dev_warn(c->dev, "MVS1 core clock CBCR %08x still off\n", v);
	wr(c, WRAPPER_PRESET_88, 0); wr(c, WRAPPER_CPU_CLOCK_CONFIG, 0);
	v = rd(c, WRAPPER_INTR_MASK) & ~(INTR_FATAL | INTR_A2H); wr(c, WRAPPER_INTR_MASK, v);
	c->intr = 0; enable_irq(c->irq);
	c->state = ST_POWERED;
	res(c, R_POWER, "ok MVS1 %lu Hz, MVS1C %lu Hz, core CBCR %08x, intr mask %08x", clk_get_rate(c->core_src), clk_get_rate(c->cvp),
	    readl(c->videocc + VIDEOCC_MVS1_CBCR), v);
	return 0;
}

static unsigned int memprot[4] = { 0x26800000, 0x24800000, 0x01000000, 0x25800000 };
module_param_array(memprot, uint, NULL, 0444);
MODULE_PARM_DESC(memprot, "cp_start,cp_size,cp_nonpixel_start,cp_nonpixel_size for qcom_scm_mem_protect_video_var");

static int step_fw(struct x1q_cvp *c)
{
	const struct firmware *fw; const char *name = "qcom/sm8250/Samsung/x1q/cvpss.mbn"; phys_addr_t reloc; int ret;
	if (c->state == ST_OFF && (ret = step_power(c))) return ret;
	if (c->state >= ST_LOADED) { res(c, R_FW, "ok already %s", st_name[c->state]); return 0; }
	of_property_read_string(c->dev->of_node, "firmware-name", &name);
	/* Samsung's TZ answers "not supported" even for the cDSP (PAS 18), which then loads and runs (x1q-pas-probe,
	 * 2026-12-05): informational only */
	if (!qcom_scm_pas_supported(CVP_PAS_ID)) dev_info(c->dev, "TZ says PAS %d not supported (ignored, as for the cDSP)\n", CVP_PAS_ID);
	ret = request_firmware(&fw, name, c->dev);
	if (ret) { res(c, R_FW, "error request_firmware %s %d", name, ret); return ret; }
	ret = qcom_mdt_load(c->dev, fw, name, CVP_PAS_ID, c->mem, c->mem_phys, c->mem_size, &reloc);
	release_firmware(fw);
	if (ret) { res(c, R_FW, "error qcom_mdt_load %d", ret); return ret; }
	ret = qcom_scm_pas_auth_and_reset(CVP_PAS_ID);
	if (ret) { res(c, R_FW, "error auth_and_reset %d", ret); return ret; }
	/* content protection ranges as msm_cvp __protect_cp_mem builds them from the stock DT (x1q-stock-fdt0.dtb,
	 * kona-cvp): cvp_sec_pixel pool 0x26800000 + 0x24800000, cvp_sec_nonpixel pool 0x01000000 + 0x25800000
	 * (cvp_hlos = 0x4b000000 + 0x90000000). The first guess (0 + 0x4b000000) got -EIO from TZ (2026-12-05). */
	ret = qcom_scm_mem_protect_video_var(memprot[0], memprot[1], memprot[2], memprot[3]);
	if (ret) dev_warn(c->dev, "mem_protect_video_var %d\n", ret);
	c->state = ST_LOADED;
	res(c, R_FW, "ok %s at %pa, auth_and_reset done, memprot %d", name, &reloc, ret);
	return 0;
}

static struct q_hdr *qh(struct x1q_cvp *c, int i) { return (struct q_hdr *)((u8 *)c->q + sizeof(struct qtbl_hdr) + i * sizeof(struct q_hdr)); }
static u32 *qa(struct x1q_cvp *c, int i) { return (u32 *)((u8 *)c->q + TBL_SIZE + (size_t)i * Q_SIZE); }

static int step_boot(struct x1q_cvp *c)
{
	struct qtbl_hdr *t = c->q; u32 v; int i, ret;
	if (c->state < ST_LOADED && (ret = step_fw(c))) return ret;
	if (c->state >= ST_BOOTED) { res(c, R_BOOT, "ok already %s", st_name[c->state]); return 0; }
	memset(c->q, 0, QMEM_SIZE); memset(c->sfr, 0, SFR_SIZE);
	*t = (struct qtbl_hdr){ 0, TBL_SIZE, sizeof(struct qtbl_hdr), sizeof(struct q_hdr), NUMQ, NUMQ };
	strscpy(t->name, "msm_v4l2_cvp", sizeof(t->name));
	for (i = 0; i < NUMQ; i++)
		*qh(c, i) = (struct q_hdr){ .status = 1, .start_addr = (u32)(c->q_dma + TBL_SIZE + (size_t)i * Q_SIZE),
			.type = QHDR_DEFAULT | i, .q_size = Q_SIZE / 4, .rx_wm = 1, .tx_wm = 1, .rx_req = i == 2 ? 0 : 1 };
	*(u32 *)c->sfr = SFR_SIZE;		/* sfr->bufSize */
	wmb();
	wr(c, CPU_CS_SCIBARG1, (u32)c->q_dma); wr(c, CPU_CS_SCIBARG2, UC_SIZE);
	wr(c, CPU_CS_SCIACMDARG2, (u32)c->q_dma); wr(c, CPU_CS_SCIACMDARG1, 1);
	wr(c, CPU_CS_SCIBCMD, (u32)c->sfr_dma);
	dev_info(c->dev, "before CTRL_INIT: CTRL_STATUS %08x\n", rd(c, CPU_CS_SCIACMDARG0));
	wr(c, CPU_CS_SCIACMD, BIT(0));				/* CTRL_INIT */
	wr(c, CPU_CS_SCIACMDARG3, 1);				/* as iris_vpu_boot_firmware does after CTRL_INIT */
	ret = readl_poll_timeout(c->base + CPU_CS_SCIACMDARG0, v, v, 1000, 2000000);
	if (ret || (v & CTRL_ERROR_STATUS_M) == 0x4 || !(v & CTRL_INIT_STATUS)) {
		res(c, R_BOOT, "error CTRL_STATUS %08x (%s), queues %pad SFR %pad, SFR '%.80s'", v, ret ? "timeout" : "not init",
		    &c->q_dma, &c->sfr_dma, (char *)c->sfr + 4); return ret ?: -ENODEV; }
	wr(c, CPU_CS_H2XSOFTINTEN, 1); wr(c, CPU_CS_X2RPMH, 0);
	c->fw_version = rd(c, CPU_CS_SCIACMDARG3);
	c->state = ST_BOOTED;
	res(c, R_BOOT, "ok CTRL_STATUS %08x, version info %08x, queues at %pad", v, c->fw_version, &c->q_dma);
	return 0;
}

static int q_write(struct x1q_cvp *c, int i, const u32 *pkt)
{
	struct q_hdr *h = qh(c, i); u32 words = pkt[0] / 4, size = Q_SIZE / 4, r = READ_ONCE(h->read_idx), w = h->write_idx, space, first;
	space = w >= r ? size - (w - r) : r - w;
	if (!words || space <= words) { h->tx_req = 1; return -ENOSPC; }
	h->tx_req = 0; first = min(words, size - w);
	memcpy(qa(c, i) + w, pkt, first * 4); if (first < words) memcpy(qa(c, i), pkt + first, (words - first) * 4);
	wmb(); h->write_idx = (w + words) % size; wmb();
	if (READ_ONCE(h->rx_req) == 1) wr(c, CPU_CS_H2ASOFTINT, 1);
	return 0;
}
static int q_read(struct x1q_cvp *c, int i, u32 *buf, u32 max)
{
	struct q_hdr *h = qh(c, i); u32 size = Q_SIZE / 4, r = h->read_idx, w = READ_ONCE(h->write_idx), words, first;
	if (r == w) { h->rx_req = 1; return -EAGAIN; }
	rmb(); words = qa(c, i)[r] / 4;
	if (!words || words > max / 4) return -EINVAL;
	first = min(words, size - r);
	memcpy(buf, qa(c, i) + r, first * 4); if (first < words) memcpy(buf + first, qa(c, i), (words - first) * 4);
	h->read_idx = (r + words) % size; h->rx_req = h->read_idx == READ_ONCE(h->write_idx); wmb();
	return 0;
}

static int step_sys_init(struct x1q_cvp *c)
{
	u32 pkt[3] = { 12, HFI_CMD_SYS_INIT, 0 }, *buf; unsigned long end; int ret, other = 0;
	if (c->state < ST_BOOTED && (ret = step_boot(c))) return ret;
	if (c->state == ST_INIT) { res(c, R_SYS, "ok already initialised"); return 0; }
	ret = q_write(c, 0, pkt);
	if (ret) { res(c, R_SYS, "error cmdq write %d", ret); return ret; }
	buf = kmalloc(SZ_16K, GFP_KERNEL); if (!buf) return -ENOMEM;
	for (end = jiffies + 5 * HZ; time_before(jiffies, end);) {
		ret = q_read(c, 1, buf, SZ_16K);
		if (!ret) {
			if (buf[1] == HFI_MSG_SYS_INIT_DONE) {
				c->state = ST_INIT;
				res(c, R_SYS, "ok SYS_INIT_DONE error_type %u (%d other messages, %d irqs, intr %08x)", buf[2], other, atomic_read(&c->irqs), c->intr);
				ret = buf[2] ? -EIO : 0; kfree(buf); return ret;
			}
			other++; dev_info(c->dev, "message %08x size %u\n", buf[1], buf[0]); continue;
		}
		if (ret != -EAGAIN) break;
		if (c->intr & INTR_FATAL) { ret = -EIO; break; }
		wait_event_timeout(c->wq, atomic_read(&c->irqs), msecs_to_jiffies(20));
	}
	res(c, R_SYS, "error %d (CTRL_STATUS %08x, intr %08x, %d irqs, SFR '%.80s')", ret == -EAGAIN ? -ETIMEDOUT : ret,
	    rd(c, CPU_CS_SCIACMDARG0), c->intr, atomic_read(&c->irqs), (char *)c->sfr + 4);
	kfree(buf); return ret == -EAGAIN ? -ETIMEDOUT : ret;
}

static void step_off(struct x1q_cvp *c)
{
	if (c->state >= ST_LOADED) { int r = qcom_scm_pas_shutdown(CVP_PAS_ID); if (r) dev_warn(c->dev, "pas shutdown %d\n", r); }
	if (c->state >= ST_POWERED) power_off(c);
}

static int dbg_show(struct seq_file *s, void *u)
{
	struct x1q_cvp *c = s->private; const char *f = (const char *)s->file->f_path.dentry->d_name.name;
	int r = !strcmp(f, "power") ? R_POWER : !strcmp(f, "fw_load") ? R_FW : !strcmp(f, "boot") ? R_BOOT : R_SYS;
	mutex_lock(&c->lock);
	if (!strcmp(f, "status")) seq_printf(s, "state %s CTRL_STATUS %08x version %08x intr %08x irqs %d\n", st_name[c->state],
		c->state ? rd(c, CPU_CS_SCIACMDARG0) : 0, c->fw_version, c->intr, atomic_read(&c->irqs));
	else seq_printf(s, "%s\n", c->last[r][0] ? c->last[r] : "not run");
	mutex_unlock(&c->lock); return 0;
}
static int dbg_open(struct inode *i, struct file *f) { return single_open(f, dbg_show, i->i_private); }
static ssize_t dbg_write(struct file *f, const char __user *u, size_t len, loff_t *pos)
{
	struct x1q_cvp *c = ((struct seq_file *)f->private_data)->private; const char *n = (const char *)f->f_path.dentry->d_name.name;
	mutex_lock(&c->lock);
	if (!strcmp(n, "power")) step_power(c); else if (!strcmp(n, "fw_load")) step_fw(c); else if (!strcmp(n, "boot")) step_boot(c);
	else if (!strcmp(n, "sys_init")) step_sys_init(c); else if (!strcmp(n, "off")) step_off(c);
	mutex_unlock(&c->lock); return len;
}
static const struct file_operations dbg_fops = { .owner = THIS_MODULE, .open = dbg_open, .read = seq_read, .write = dbg_write, .llseek = seq_lseek, .release = single_release };

static int x1q_cvp_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev; struct x1q_cvp *c; struct resource mem; int i, ret;
	static const char *const files[] = { "power", "fw_load", "boot", "sys_init", "off", "status" };

	c = devm_kzalloc(dev, sizeof(*c), GFP_KERNEL); if (!c) return -ENOMEM;
	c->dev = dev; mutex_init(&c->lock); init_waitqueue_head(&c->wq);
	{	/* not claimed: the 1 MB "cvp" window contains videocc at 0xabf0000, which the videocc driver owns
		 * (2026-12-05 on the device: devm_platform_ioremap_resource -> -EBUSY) */
		struct resource *r = platform_get_resource_byname(pdev, IORESOURCE_MEM, "cvp");

		if (!r) return -EINVAL;
		c->base = devm_ioremap(dev, r->start, resource_size(r)); if (!c->base) return -ENOMEM;
	}
	{
		struct resource *r = platform_get_resource_byname(pdev, IORESOURCE_MEM, "videocc");	/* shared with videocc: not claimed */

		if (!r)
			return -EINVAL;
		c->videocc = devm_ioremap(dev, r->start, resource_size(r));
		if (!c->videocc)
			return -ENOMEM;
	}
	c->axi = devm_clk_get(dev, "gcc_video_axi1"); c->cvp = devm_clk_get(dev, "cvp_clk"); c->core_src = devm_clk_get(dev, "core_src");
	if (IS_ERR(c->axi) || IS_ERR(c->cvp) || IS_ERR(c->core_src)) return dev_err_probe(dev, -EPROBE_DEFER, "clocks\n");
	c->rst_axi = devm_reset_control_get_exclusive(dev, "cvp_axi_reset"); c->rst_core = devm_reset_control_get_exclusive(dev, "cvp_core_reset");
	if (IS_ERR(c->rst_axi) || IS_ERR(c->rst_core)) return dev_err_probe(dev, -EPROBE_DEFER, "resets\n");
	c->icc_cfg = devm_of_icc_get(dev, "cpu-cfg"); c->icc_mem = devm_of_icc_get(dev, "video-mem");
	if (IS_ERR(c->icc_cfg) || IS_ERR(c->icc_mem)) return dev_err_probe(dev, -EPROBE_DEFER, "interconnects\n");
	c->pd_mmcx = dev_pm_domain_attach_by_name(dev, "mmcx"); c->pd_cvp = dev_pm_domain_attach_by_name(dev, "cvp");
	c->pd_core = dev_pm_domain_attach_by_name(dev, "core");
	if (IS_ERR_OR_NULL(c->pd_mmcx) || IS_ERR_OR_NULL(c->pd_cvp) || IS_ERR_OR_NULL(c->pd_core)) { ret = -EPROBE_DEFER; goto err_pd; }
	ret = of_reserved_mem_region_to_resource(dev->of_node, 0, &mem); if (ret) goto err_pd;
	c->mem_phys = mem.start; c->mem_size = resource_size(&mem);
	c->mem = devm_ioremap_wc(dev, c->mem_phys, c->mem_size); if (!c->mem) { ret = -ENOMEM; goto err_pd; }
	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(31));	/* IOVA inside msm_cvp's HLOS pool 0x4b000000.. */
	if (ret) goto err_pd;
	/* queues and SFR in ONE allocation: the firmware checks that both lie in the UC region (SCIBARG1/2); with two
	 * allocations the SFR IOVA fell outside and CTRL_STATUS said 0x4 "invalid UC region" (2026-12-05 on the device) */
	c->q = dmam_alloc_coherent(dev, UC_SIZE, &c->q_dma, GFP_KERNEL);
	if (!c->q) { ret = -ENOMEM; goto err_pd; }
	c->sfr = (u8 *)c->q + QMEM_SIZE; c->sfr_dma = c->q_dma + QMEM_SIZE;
	if (c->q_dma < 0x4b000000 || c->sfr_dma < 0x4b000000) dev_warn(dev, "queue IOVA %pad / SFR %pad inside the CP range\n", &c->q_dma, &c->sfr_dma);
	c->irq = platform_get_irq(pdev, 0); if (c->irq < 0) { ret = c->irq; goto err_pd; }
	ret = devm_request_irq(dev, c->irq, cvp_irq, IRQF_NO_AUTOEN, "x1q-cvp", c); if (ret) goto err_pd;
	platform_set_drvdata(pdev, c);
	c->dbg = debugfs_create_dir("x1q-cvp", NULL);
	for (i = 0; i < ARRAY_SIZE(files); i++) debugfs_create_file(files[i], 0600, c->dbg, c, &dbg_fops);
	dev_info(dev, "x1q-cvp ready (fw region %pa, queues %pad, smmu %s); nothing powered until a debugfs step\n",
		 &c->mem_phys, &c->q_dma, device_iommu_mapped(dev) ? "yes" : "no");
	return 0;
err_pd:
	if (!IS_ERR_OR_NULL(c->pd_core)) dev_pm_domain_detach(c->pd_core, false);
	if (!IS_ERR_OR_NULL(c->pd_cvp)) dev_pm_domain_detach(c->pd_cvp, false);
	if (!IS_ERR_OR_NULL(c->pd_mmcx)) dev_pm_domain_detach(c->pd_mmcx, false);
	return ret;
}
static void x1q_cvp_remove(struct platform_device *pdev)
{
	struct x1q_cvp *c = platform_get_drvdata(pdev);
	debugfs_remove_recursive(c->dbg); mutex_lock(&c->lock); step_off(c); mutex_unlock(&c->lock);
	dev_pm_domain_detach(c->pd_core, false); dev_pm_domain_detach(c->pd_cvp, false); dev_pm_domain_detach(c->pd_mmcx, false);
}
static const struct of_device_id x1q_cvp_match[] = { { .compatible = "x1q,sm8250-cvp" }, { } };
MODULE_DEVICE_TABLE(of, x1q_cvp_match);
static struct platform_driver x1q_cvp_driver = { .probe = x1q_cvp_probe, .remove = x1q_cvp_remove,
	.driver = { .name = "x1q-cvp", .of_match_table = x1q_cvp_match } };
module_platform_driver(x1q_cvp_driver);
MODULE_DESCRIPTION("SC-51A (SM8250) CVP bring-up: power, firmware, HFI SYS_INIT");
MODULE_LICENSE("GPL");
