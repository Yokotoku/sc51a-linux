/* SPDX-License-Identifier: GPL-2.0-only */
/* SC-51A: interface between x1q-npucc and x1q-npu (Claude, 2026-12-05) */
#ifndef X1Q_NPUCC_API_H
#define X1Q_NPUCC_API_H
void x1q_npucc_reconfigure(void);	/* re-apply the PLL settings before the NPU is powered */
/* re-program the NPU's RCGs (CAL_HM0 and CAL_HM1 together, core, lmh, Q6) to their rates after the NPU clocks are
 * enabled; buf gets "name MHz CFG before->after" per RCG. Without it HM1 ran from XO and RCGs lost on power-off stayed
 * at their reset value (journal #139). */
int x1q_npucc_sync_hm(char *buf, size_t len);
#endif
