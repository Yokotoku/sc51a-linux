// SPDX-License-Identifier: GPL-2.0-only
/*
 * SC-51A x1q-pas-probe: ask TrustZone whether it accepts a PIL firmware region, WITHOUT loading or starting anything
 * (Claude, 2026-12-05, docs/accel-bringup.md, journal #126). For each address in addrs[]: pas_init_image (the
 * firmware's signed metadata) -> pas_mem_setup(addr, size) -> pas_shutdown (release). Results in dmesg.
 *   insmod x1q-pas-probe.ko fw=qcom/sm8250/Samsung/x1q/cdsp.mbn pas=18 size=0x1400000 addrs=0x87800000,0x8e300000
 * Only use addresses that are reserved no-map in the running DT (the region is handed to the subsystem by TZ).
 * The module unloads itself (init returns -EAGAIN after the test).
 */
#include <linux/firmware.h>
#include <linux/firmware/qcom/qcom_scm.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/soc/qcom/mdt_loader.h>

static char *fw = "qcom/sm8250/Samsung/x1q/cdsp.mbn";
static int pas = 18;
static unsigned long size = 0x1400000;
static unsigned long addrs[4]; static int naddrs;
module_param(fw, charp, 0444); module_param(pas, int, 0444); module_param(size, ulong, 0444);
module_param_array(addrs, ulong, &naddrs, 0444);

static int __init pas_probe_init(void)
{
	struct platform_device *pdev = platform_device_register_simple("x1q-pas-probe", -1, NULL, 0);
	const struct firmware *f; void *md; size_t mdlen; int i, r1, r2, r3;

	if (IS_ERR(pdev)) return PTR_ERR(pdev);
	if (!qcom_scm_is_available()) { pr_err("x1q-pas-probe: no SCM\n"); goto out; }
	pr_info("x1q-pas-probe: pas %d supported=%d fw %s size %#lx\n", pas, qcom_scm_pas_supported(pas), fw, size);
	if (request_firmware(&f, fw, &pdev->dev)) { pr_err("x1q-pas-probe: no firmware %s\n", fw); goto out; }
	for (i = 0; i < naddrs; i++) {
		md = qcom_mdt_read_metadata(f, &mdlen, fw, &pdev->dev);
		if (IS_ERR(md)) { pr_err("x1q-pas-probe: metadata %ld\n", PTR_ERR(md)); break; }
		r1 = qcom_scm_pas_init_image(pas, md, mdlen, NULL); kfree(md);
		r2 = r1 ? -1 : qcom_scm_pas_mem_setup(pas, addrs[i], size);
		r3 = qcom_scm_pas_shutdown(pas);
		pr_info("x1q-pas-probe: pas %d addr %#lx size %#lx: init_image %d, mem_setup %d, shutdown %d -> %s\n",
			pas, addrs[i], size, r1, r2, r3, !r1 && !r2 ? "ACCEPTED" : "rejected");
	}
	release_firmware(f);
out:
	platform_device_unregister(pdev);
	return -EAGAIN;		/* nothing stays loaded */
}
module_init(pas_probe_init);
MODULE_DESCRIPTION("SC-51A: test which PIL regions TrustZone accepts (no load, no start)");
MODULE_LICENSE("GPL");
