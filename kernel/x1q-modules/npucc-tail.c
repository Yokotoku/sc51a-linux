
/* ---- written for mainline (not generated) ---- */
static struct gdsc npu_core_gdsc = {
	.gdscr = 0x1004,
	.pd = { .name = "npu_core_gdsc" },
	.pwrsts = PWRSTS_OFF_ON,
	.flags = RETAIN_FF_ENABLE,		/* downstream: qcom,retain-regs */
};

static struct gdsc *npu_cc_gdscs[] = {
	[NPU_CORE_GDSC] = &npu_core_gdsc,
};

static struct clk_regmap *npu_cc_clocks[] = {
	[NPU_CC_BTO_CORE_CLK] = &npu_cc_bto_core_clk.clkr,
	[NPU_CC_BWMON_CLK] = &npu_cc_bwmon_clk.clkr,
	[NPU_CC_CAL_HM0_CDC_CLK] = &npu_cc_cal_hm0_cdc_clk.clkr,
	[NPU_CC_CAL_HM0_CLK] = &npu_cc_cal_hm0_clk.clkr,
	[NPU_CC_CAL_HM0_CLK_SRC] = &npu_cc_cal_hm0_clk_src.clkr,
	[NPU_CC_CAL_HM0_DPM_IP_CLK] = &npu_cc_cal_hm0_dpm_ip_clk.clkr,
	[NPU_CC_CAL_HM0_PERF_CNT_CLK] = &npu_cc_cal_hm0_perf_cnt_clk.clkr,
	[NPU_CC_CAL_HM1_CDC_CLK] = &npu_cc_cal_hm1_cdc_clk.clkr,
	[NPU_CC_CAL_HM1_CLK] = &npu_cc_cal_hm1_clk.clkr,
	[NPU_CC_CAL_HM1_CLK_SRC] = &npu_cc_cal_hm1_clk_src.clkr,
	[NPU_CC_CAL_HM1_DPM_IP_CLK] = &npu_cc_cal_hm1_dpm_ip_clk.clkr,
	[NPU_CC_CAL_HM1_PERF_CNT_CLK] = &npu_cc_cal_hm1_perf_cnt_clk.clkr,
	[NPU_CC_CORE_CLK] = &npu_cc_core_clk.clkr,
	[NPU_CC_CORE_CLK_SRC] = &npu_cc_core_clk_src.clkr,
	[NPU_CC_DL_DPM_CLK] = &npu_cc_dl_dpm_clk.clkr,
	[NPU_CC_DL_LLM_CLK] = &npu_cc_dl_llm_clk.clkr,
	[NPU_CC_DPM_CLK] = &npu_cc_dpm_clk.clkr,
	[NPU_CC_DPM_TEMP_CLK] = &npu_cc_dpm_temp_clk.clkr,
	[NPU_CC_DPM_XO_CLK] = &npu_cc_dpm_xo_clk.clkr,
	[NPU_CC_DSP_AHBM_CLK] = &npu_cc_dsp_ahbm_clk.clkr,
	[NPU_CC_DSP_AHBS_CLK] = &npu_cc_dsp_ahbs_clk.clkr,
	[NPU_CC_DSP_AXI_CLK] = &npu_cc_dsp_axi_clk.clkr,
	[NPU_CC_DSP_BWMON_AHB_CLK] = &npu_cc_dsp_bwmon_ahb_clk.clkr,
	[NPU_CC_DSP_BWMON_CLK] = &npu_cc_dsp_bwmon_clk.clkr,
	[NPU_CC_ISENSE_CLK] = &npu_cc_isense_clk.clkr,
	[NPU_CC_LLM_CLK] = &npu_cc_llm_clk.clkr,
	[NPU_CC_LLM_CURR_CLK] = &npu_cc_llm_curr_clk.clkr,
	[NPU_CC_LLM_TEMP_CLK] = &npu_cc_llm_temp_clk.clkr,
	[NPU_CC_LLM_XO_CLK] = &npu_cc_llm_xo_clk.clkr,
	[NPU_CC_LMH_CLK_SRC] = &npu_cc_lmh_clk_src.clkr,
	[NPU_CC_NOC_AHB_CLK] = &npu_cc_noc_ahb_clk.clkr,
	[NPU_CC_NOC_AXI_CLK] = &npu_cc_noc_axi_clk.clkr,
	[NPU_CC_NOC_DMA_CLK] = &npu_cc_noc_dma_clk.clkr,
	[NPU_CC_PLL0] = &npu_cc_pll0.clkr,
	[NPU_CC_PLL0_OUT_EVEN] = &npu_cc_pll0_out_even.clkr,
	[NPU_CC_PLL1] = &npu_cc_pll1.clkr,
	[NPU_CC_PLL1_OUT_EVEN] = &npu_cc_pll1_out_even.clkr,
	[NPU_CC_RSC_XO_CLK] = &npu_cc_rsc_xo_clk.clkr,
	[NPU_CC_S2P_CLK] = &npu_cc_s2p_clk.clkr,
	[NPU_CC_XO_CLK] = &npu_cc_xo_clk.clkr,
	[NPU_CC_XO_CLK_SRC] = &npu_cc_xo_clk_src.clkr,
};

static struct clk_hw *npu_cc_hws[] = { &npu_cc_crc_div.hw };

static const struct qcom_reset_map npu_cc_resets[] = {
	[NPU_CC_CAL_HM0_BCR] = { 0x10f0 },
	[NPU_CC_CAL_HM1_BCR] = { 0x1130 },
	[NPU_CC_CORE_BCR] = { 0x1000 },
	[NPU_CC_DPM_TEMP_CLK_ARES] = { 0x10c4, 2 },
	[NPU_CC_DSP_BCR] = { 0x1200 },
	[NPU_CC_LLM_CURR_CLK_ARES] = { 0x10d4, 2 },
	[NPU_CC_LLM_TEMP_CLK_ARES] = { 0x10c8, 2 },
};

static const struct regmap_config npu_cc_regmap_config = {
	.name = "npu_cc", .reg_bits = 32, .reg_stride = 4, .val_bits = 32, .max_register = 0xa060, .fast_io = true,
};

static const struct qcom_cc_desc npu_cc_desc = {
	.config = &npu_cc_regmap_config,
	.clks = npu_cc_clocks, .num_clks = ARRAY_SIZE(npu_cc_clocks),
	.clk_hws = npu_cc_hws, .num_clk_hws = ARRAY_SIZE(npu_cc_hws),
	.resets = npu_cc_resets, .num_resets = ARRAY_SIZE(npu_cc_resets),
	.gdscs = npu_cc_gdscs, .num_gdscs = ARRAY_SIZE(npu_cc_gdscs),
};

static struct clk_regmap *npu_dspcc_clocks[] = {
	[NPU_DSP_CORE_CLK_SRC] = &npu_dsp_core_clk_src.clkr,
	[NPU_Q6SS_PLL] = &npu_q6ss_pll.clkr,
};

static const struct regmap_config npu_dspcc_regmap_config = {
	.name = "npu_dspcc", .reg_bits = 32, .reg_stride = 4, .val_bits = 32, .max_register = 0x10050, .fast_io = true,
};

static const struct qcom_cc_desc npu_dspcc_desc = {
	.config = &npu_dspcc_regmap_config,
	.clks = npu_dspcc_clocks, .num_clks = ARRAY_SIZE(npu_dspcc_clocks),
};

/*
 * x1q-npu calls this before it powers the NPU: the PLL settings do not survive the NPU power-down. 2026-12-05 on the
 * device: after x1q-npu was removed and loaded again, npu_cc_pll1 "failed to enable" (and cal_hm0 -110) until
 * x1q-npucc was reloaded (journal #136). The PLLs must be off (they are, all NPU clocks are off at that point).
 */
#include "x1q-npucc-api.h"
static struct regmap *npucc_regmap, *dspcc_regmap;
static void npucc_configure(void)
{
	if (npucc_regmap) {
		clk_lucid_pll_configure(&npu_cc_pll0, npucc_regmap, &npu_cc_pll0_config);
		clk_lucid_pll_configure(&npu_cc_pll1, npucc_regmap, &npu_cc_pll1_config);
		/* downstream "custom registers" of PLL0's config: CRC settings of the two CAL_HM blocks */
		regmap_write(npucc_regmap, HM0_CRC_MND_CFG, CRC_MND_CFG_SETTING);
		regmap_write(npucc_regmap, HM0_CRC_SID_FSM_CTRL, CRC_SID_FSM_CTRL_SETTING);
		regmap_write(npucc_regmap, HM1_CRC_MND_CFG, CRC_MND_CFG_SETTING);
		regmap_write(npucc_regmap, HM1_CRC_SID_FSM_CTRL, CRC_SID_FSM_CTRL_SETTING);
	}
	if (dspcc_regmap)
		clk_lucid_pll_configure(&npu_q6ss_pll, dspcc_regmap, &npu_q6ss_pll_config);
}
void x1q_npucc_reconfigure(void) { npucc_configure(); }
EXPORT_SYMBOL_GPL(x1q_npucc_reconfigure);

/* Re-program the NPU's RCGs to the rates the clock framework has for them. Call with the NPU clocks enabled.
 *  - CAL_HM1's branches are fed by CAL_HM1's own RCG (0x1140) in hardware, although here (as downstream) they hang below
 *    CAL_HM0's RCG. Downstream programs the two RCGs together ("dependent" rcg2 ops); with plain ops nobody wrote 0x1140,
 *    so HM1 ran from XO (19.2 MHz): every other NPU inference took ~93 ms instead of ~6 ms (journal #139).
 *  - after an NPU power cycle an RCG may be back at its reset value while the clock framework still has the old rate
 *    and skips clk_set_rate() (inference stayed slow after a stop until reboot, journal #136/#139).
 * Writes a "name CFG before->after" line per RCG into buf. */
int x1q_npucc_sync_hm(char *buf, size_t len)
{
	static struct clk_rcg2 *const rcgs[] = { &npu_cc_cal_hm0_clk_src, &npu_cc_cal_hm1_clk_src, &npu_cc_core_clk_src,
						 &npu_cc_lmh_clk_src, &npu_dsp_core_clk_src };
	struct clk_hw *hm0 = &npu_cc_cal_hm0_clk_src.clkr.hw;
	int i, ret = 0, o = 0;

	if (!npucc_regmap || !dspcc_regmap) return -ENODEV;
	buf[0] = 0;
	for (i = 0; i < ARRAY_SIZE(rcgs); i++) {
		struct clk_rcg2 *r = rcgs[i]; struct clk_hw *hw = &r->clkr.hw, *src = r == &npu_cc_cal_hm1_clk_src ? hm0 : hw;
		struct clk_hw *p = clk_hw_get_parent(src);
		unsigned long rate = clk_hw_get_rate(src), prate = p ? clk_hw_get_rate(p) : 0;
		u32 before = 0, after = 0; int e;

		regmap_read(r->clkr.regmap, r->cmd_rcgr + 4, &before);
		e = clk_rcg2_ops.set_rate(hw, rate, prate);
		regmap_read(r->clkr.regmap, r->cmd_rcgr + 4, &after);
		if (e && !ret) ret = e;
		o += scnprintf(buf + o, len - o, "%s%s %lu %08x->%08x%s", i ? ", " : "", clk_hw_get_name(hw), rate / 1000000,
			       before, after, e ? " ERR" : "");
	}
	return ret;
}
EXPORT_SYMBOL_GPL(x1q_npucc_sync_hm);

static int x1q_npucc_probe(struct platform_device *pdev)
{
	const struct qcom_cc_desc *desc = of_device_get_match_data(&pdev->dev);
	struct regmap *regmap;
	struct clk *iface;
	int ret;

	/* GCC_NPU_CFG_AHB_CLK (critical in Samsung's GCC, not in mainline): keep it on while this provider exists */
	iface = devm_clk_get_optional_enabled(&pdev->dev, "iface");
	if (IS_ERR(iface))
		return dev_err_probe(&pdev->dev, PTR_ERR(iface), "iface clock\n");

	ret = devm_pm_runtime_enable(&pdev->dev);
	if (ret)
		return ret;
	ret = pm_runtime_resume_and_get(&pdev->dev);
	if (ret)
		return ret;

	regmap = qcom_cc_map(pdev, desc);
	if (IS_ERR(regmap)) {
		pm_runtime_put(&pdev->dev);
		return PTR_ERR(regmap);
	}

	if (desc == &npu_cc_desc)
		npucc_regmap = regmap;
	else
		dspcc_regmap = regmap;
	npucc_configure();

	ret = qcom_cc_really_probe(&pdev->dev, desc, regmap);
	pm_runtime_put(&pdev->dev);
	if (!ret)
		dev_info(&pdev->dev, "x1q: registered %s clocks\n", desc == &npu_cc_desc ? "NPU_CC" : "NPU QDSP6SS");
	return ret;
}

static const struct of_device_id x1q_npucc_match[] = {
	{ .compatible = "x1q,sm8250-npucc", .data = &npu_cc_desc },
	{ .compatible = "x1q,sm8250-npu-dspcc", .data = &npu_dspcc_desc },
	{ }
};
MODULE_DEVICE_TABLE(of, x1q_npucc_match);

static struct platform_driver x1q_npucc_driver = {
	.probe = x1q_npucc_probe,
	.driver = { .name = "x1q-npucc", .of_match_table = x1q_npucc_match },
};
module_platform_driver(x1q_npucc_driver);

MODULE_DESCRIPTION("SC-51A (SM8250) NPU clock controller, from Samsung's npucc-kona.c");
MODULE_LICENSE("GPL");
