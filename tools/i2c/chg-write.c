// SPDX-License-Identifier: GPL-2.0-only
/*
 * chg-write (Claude): guarded single-byte write to the MAX77705 CHARGER only.
 *
 * Safety rules (enforced in code):
 *   - I2C address is fixed to 0x69 (charger). No other device can be written.
 *   - Only allow-listed registers and bits:
 *       0xB9 CHG_CNFG_02  bits 5:0 CHG_CC_LIM  code 0x02..0x0A (100..500 mA, 50 mA/step)
 *       0xBB CHG_CNFG_04  bits 5:0 CHG_CV_PRM  code 0x00..0x04 (4.00..4.20 V; never higher)
 *       0xC0 CHG_CNFG_09  bit  7   CHG_EN
 *                         bits 6:0 CHGIN_LIM   code 0x10..0x64 (400..2500 mA, 25 mA/step; up to 0x3C = 1500 mA
 *                                              until 2026-12-04. 2500 mA stays inside the hub's 5 V 3 A; journal #115)
 *       0xBD CHG_CNFG_06  bits 1:0 WDTCLR      new must be 01; CHGPROT (bits 3:2) must be 11
 *                         or: CHGPROT 00/01/10 -> 11 (unlock the charger settings, as mainline max77705_charger does
 *                         at init; 2026-12-11: the USB-C block reset after a full power-off left it locked, so
 *                         CC/CV/ILIM writes were ignored, journal #141). No other bit may change.
 *   - All other bits of the register must stay as they are.
 *   - Compare-and-swap: the current value must equal EXPECTED, else abort.
 *   - Read back after writing; mismatch -> exit 3.
 *   - --dry-run: check everything, print the plan, write nothing.
 * Field layout from mainline include/linux/power/max77705_charger.h.
 *
 * usage: chg-write /dev/i2c-N REG EXPECTED NEW [--dry-run]
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>

#define CHG_ADDR 0x69

static int rd(int fd, uint8_t reg, uint8_t *v)
{
	struct i2c_msg m[2] = {
		{ .addr = CHG_ADDR, .flags = 0, .len = 1, .buf = &reg },
		{ .addr = CHG_ADDR, .flags = I2C_M_RD, .len = 1, .buf = v },
	};
	struct i2c_rdwr_ioctl_data d = { .msgs = m, .nmsgs = 2 };
	return ioctl(fd, I2C_RDWR, &d) < 0 ? -1 : 0;
}

static int wr(int fd, uint8_t reg, uint8_t v)
{
	uint8_t b[2] = { reg, v };
	struct i2c_msg m = { .addr = CHG_ADDR, .flags = 0, .len = 2, .buf = b };
	struct i2c_rdwr_ioctl_data d = { .msgs = &m, .nmsgs = 1 };
	return ioctl(fd, I2C_RDWR, &d) < 0 ? -1 : 0;
}

int main(int argc, char **argv)
{
	unsigned long reg, exp, nw;
	uint8_t cur, rb, code;
	int dry, fd;

	if (argc < 5 || argc > 6) {
		fprintf(stderr, "usage: %s /dev/i2c-N REG EXPECTED NEW [--dry-run]\n", argv[0]);
		return 2;
	}
	reg = strtoul(argv[2], NULL, 0);
	exp = strtoul(argv[3], NULL, 0);
	nw = strtoul(argv[4], NULL, 0);
	dry = (argc == 6 && !strcmp(argv[5], "--dry-run"));
	if (argc == 6 && !dry) {
		fprintf(stderr, "unknown option %s\n", argv[5]);
		return 2;
	}
	if (exp > 0xff || nw > 0xff) {
		fprintf(stderr, "REFUSE: values must be bytes\n");
		return 2;
	}
	if (reg == 0xB9 || reg == 0xBB) {
		if ((exp ^ nw) & 0xC0) {
			fprintf(stderr, "REFUSE: bits 7:6 must not change (0x%02lx -> 0x%02lx)\n", exp, nw);
			return 2;
		}
		code = nw & 0x3F;
		if (reg == 0xB9 && (code < 0x02 || code > 0x0A)) {
			fprintf(stderr, "REFUSE: CHG_CC code 0x%02x outside 0x02..0x0A (100..500 mA)\n", code);
			return 2;
		}
		if (reg == 0xBB && code > 0x04) {
			fprintf(stderr, "REFUSE: CHG_CV code 0x%02x above 0x04 (4.20 V)\n", code);
			return 2;
		}
	} else if (reg == 0xC0) {
		code = nw & 0x7F;
		if (((exp ^ nw) & 0x7F) && (code < 0x10 || code > 0x64)) {
			fprintf(stderr, "REFUSE: CHGIN_LIM code 0x%02x outside 0x10..0x64 (400..2500 mA)\n", code);
			return 2;
		}
	} else if (reg == 0xBD && (exp & 0x0C) != 0x0C) {
		if (nw != (exp | 0x0C)) {
			fprintf(stderr, "REFUSE: locked 0xBD may only get CHGPROT=11 (expected new 0x%02lx)\n", exp | 0x0C);
			return 2;
		}
	} else if (reg == 0xBD) {
		if ((exp & 0x0C) != 0x0C) {
			fprintf(stderr, "REFUSE: CHGPROT not unlocked in expected 0x%02lx\n", exp);
			return 2;
		}
		if (nw != ((exp & ~0x03UL) | 0x01)) {
			fprintf(stderr, "REFUSE: 0xBD may only get WDTCLR=01 (expected new 0x%02lx)\n", (exp & ~0x03UL) | 0x01);
			return 2;
		}
	} else {
		fprintf(stderr, "REFUSE: register 0x%02lx is not allow-listed\n", reg);
		return 2;
	}

	fd = open(argv[1], O_RDWR);
	if (fd < 0) {
		fprintf(stderr, "open %s: %s\n", argv[1], strerror(errno));
		return 1;
	}
	if (rd(fd, (uint8_t)reg, &cur) < 0) {
		fprintf(stderr, "read 0x%02lx failed\n", reg);
		close(fd);
		return 1;
	}
	if (cur != exp) {
		fprintf(stderr, "ABORT: reg 0x%02lx is 0x%02x, expected 0x%02lx. Nothing written.\n", reg, cur, exp);
		close(fd);
		return 4;
	}
	if (dry) {
		printf("DRY-RUN: reg 0x%02lx 0x%02x -> 0x%02lx (would write)\n", reg, cur, nw);
		close(fd);
		return 0;
	}
	if (wr(fd, (uint8_t)reg, (uint8_t)nw) < 0) {
		fprintf(stderr, "write 0x%02lx failed\n", reg);
		close(fd);
		return 1;
	}
	usleep(2000);
	if (rd(fd, (uint8_t)reg, &rb) < 0 ||
	    (reg == 0xBD ? ((rb & ~0x03) != (nw & ~0x03UL) || (rb & 0x03) > 0x01) : rb != nw)) {
		/* 0xBD: WDTCLR may self-clear; bits 7:2 must match, bits 1:0 = 00 or 01. */
		fprintf(stderr, "ERROR: readback 0x%02x != 0x%02lx\n", rb, nw);
		close(fd);
		return 3;
	}
	printf("OK: reg 0x%02lx 0x%02x -> 0x%02x (verified)\n", reg, cur, rb);
	close(fd);
	return 0;
}
