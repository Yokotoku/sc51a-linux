// SPDX-License-Identifier: GPL-2.0-only
/*
 * usbc-op (Claude, 2026-11-26): guarded access to the MAX77705 USB Type-C block (I2C 0x25).
 *
 * Commands (nothing else can be sent; enforced in code):
 *   status          READ-ONLY. Registers 0x00, 0x01, 0x06..0x0D (the read-to-clear interrupt
 *                   registers 0x02..0x05 are NOT read).
 *   ccctrl-read N   Mailbox opcode 0x0B / 0x0D / 0x0F (CC Control 1/2/3 READ). No data. Changes nothing.
 *   ctrl1-read      Mailbox opcode 0x05 (CTRL1 READ: USB 2 data switch COMN1SW[2:0] / COMP2SW[5:3],
 *                   1 = USB to the AP, 7 = open). Changes nothing.
 *   usb2-connect    (2026-11-27, user approval) If CTRL1 reads 0x3F (both switches open), write 0x09
 *                   (both = USB to the AP; the value while USB works) with opcode 0x06, read back.
 *                   Any other current value: nothing written (exit 6). After a re-plug the firmware leaves
 *                   the switch open (journal #60; same note in r8q-arch patch 0009).
 *   pr-swap         Mailbox opcode 0x37 (swap request) with data 0x02 = USB-PD PR_SWAP. The partner
 *                   decides (Accept/Reject); a standard USB-PD request.
 *   cc-redetect     Software re-plug (added 2026-11-26, user approval): CC Control 1 must read 0x1F
 *                   (DRP + detection on). Write 0x1E (CCDetEn off), wait 1 s, write 0x1F, read back.
 *                   If it already reads 0x1E (an interrupted run), only restores 0x1F.
 *   cc-restore      If CC Control 1 reads 0x1E, write 0x1F. Otherwise change nothing. (run at every start)
 *   cc-init         (2026-11-27, user approval) If CC Control 1 reads 0x97 (power-on default after a full
 *                   power-off), write 0x1F (the value Samsung's software leaves; PD and re-plug worked with it),
 *                   read back. 0x1F already: nothing. Other values: nothing (exit 6). A full power-off resets it.
 *   manual-swap     Mailbox opcode 0x37 with data 0x04 = Type-C manual role swap (Samsung: used to reverse
 *                   the attached roles). Transient, not stored. Added 2026-11-26 with user approval, for the
 *                   stuck no-connection state (journal #57).
 *   add --dry-run to print the bytes that would be written and write nothing.
 * The ONLY CC write allowed: CC Control 1 (opcode 0x0C) with 0x1E or 0x1F, and only when the current
 * value is 0x1F or 0x1E (the firmware keeps this setting across reboots, so nothing else is allowed).
 * Never sent: other CC control writes, manual role swap, charger / OTG / VBUS opcodes, firmware opcodes.
 * SIGINT/SIGTERM/SIGHUP are blocked while detection is off.
 *
 * Mailbox protocol (Samsung SM8250 kernel, drivers/ccic/max77705_usbc.c, read for the protocol only):
 *   write [0x21: opcode, data...]; if the data is shorter than 32 bytes write 0x41 = 0x00 (end);
 *   the firmware raises UIC_INT (0x02) bit 7 APCmdResI; the reply is at 0x51: [opcode echo, data...].
 * UIC_INT is read-to-clear. No kernel driver uses this block on x1q (checked 2026-11-26).
 * A lock file (/run/x1q-usbc.lock, flock) serialises users of the mailbox.
 *
 * usage: usbc-op /dev/i2c-N status | ccctrl-read 1|2|3 | pr-swap | manual-swap | cc-redetect | cc-restore
 *        [--dry-run]
 * exit: 0 ok, 2 usage, 3 I2C error, 4 reply echo mismatch, 5 no reply flag (reply still printed),
 *       6 CC Control 1 has an unexpected value (nothing written), 7 could not restore 0x1F
 * Added 2026-11-29 (docs/usbc-pd.md, user approval for tests E1/E3):
 *   block-reset   reset the USB Type-C block only: reg 0x80 = 0x0F, wait 100 ms (Samsung
 *                 max77705_reset_ic(), done by Android at every shutdown), then print the status
 *   samsung-init  what Samsung does after that reset: interrupt masks 0x0E..0x11 = 04 20 00 F0,
 *                 read UIC_INT (clear), opcode 0x54 data 0x00 (auto VBUS off), CCCTRL1_W 0x1F,
 *                 read CC Control 1 back
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>

#define USBC_ADDR 0x25
#define REG_UIC_INT 0x02
#define REG_OPCODE 0x21
#define REG_OPCODE_END 0x41
#define REG_OPCODE_RES 0x51
#define UIC_INT_APCMDRES 0x80

static int fd;

static int rdn(uint8_t reg, uint8_t *v, int n)
{
	struct i2c_msg m[2] = {
		{ .addr = USBC_ADDR, .flags = 0, .len = 1, .buf = &reg },
		{ .addr = USBC_ADDR, .flags = I2C_M_RD, .len = (uint16_t)n, .buf = v },
	};
	struct i2c_rdwr_ioctl_data d = { .msgs = m, .nmsgs = 2 };
	return ioctl(fd, I2C_RDWR, &d) < 0 ? -1 : 0;
}

static int wrn(const uint8_t *b, int n) /* b[0] = register */
{
	struct i2c_msg m = { .addr = USBC_ADDR, .flags = 0, .len = (uint16_t)n, .buf = (uint8_t *)b };
	struct i2c_rdwr_ioctl_data d = { .msgs = &m, .nmsgs = 1 };
	return ioctl(fd, I2C_RDWR, &d) < 0 ? -1 : 0;
}

static const char *ccstat_name(int s)
{
	static const char *n[] = { "none", "SINK", "SOURCE", "audio", "debug", "error", "disabled", "rfu" };
	return n[s & 7];
}

static int do_status(void)
{
	uint8_t a[2], b[8];
	if (rdn(0x00, a, 2) || rdn(0x06, b, 8)) { perror("i2c read"); return 3; }
	/* b: 06 USBC_STATUS1, 07 USBC_STATUS2 (SYSMsg), 08 BC_STATUS, 09 FW_MINOR,
	 *    0A CC_STATUS0, 0B CC_STATUS1, 0C PD_STATUS0 (PDMsg), 0D PD_STATUS1 */
	uint8_t cc0 = b[4], bc = b[2], pd1 = b[7];
	printf("hw=0x%02x fw=0x%02x.%02x usbc_status1=0x%02x sysmsg=0x%02x bc_status=0x%02x "
	       "cc_status0=0x%02x cc_status1=0x%02x pd_status0=0x%02x pd_status1=0x%02x\n",
	       a[0], a[1], b[3], b[0], b[1], bc, cc0, b[5], b[6], pd1);
	printf("ccstat=%s ccpin=%d ccistat=%d vconn=%d vbusdet=%d chgtyp=%d pdmsg=0x%02x data_role=%s psrdy=%d\n",
	       ccstat_name(cc0 & 7), (cc0 >> 6) & 3, (cc0 >> 4) & 3, (cc0 >> 3) & 1,
	       (bc >> 7) & 1, bc & 3, b[6], (pd1 & 0x80) ? "DFP" : "UFP", (pd1 >> 4) & 1);
	return 0;
}

static uint8_t last_reply[33];

static int mailbox(uint8_t opcode, const uint8_t *data, int dlen, int rlen, int dry)
{
	uint8_t w[34], end[2] = { REG_OPCODE_END, 0x00 }, intv = 0, res[33];
	int i, got = 0, waited = 0;
	struct timespec ts = { 0, 10 * 1000 * 1000 };

	w[0] = REG_OPCODE; w[1] = opcode;
	if (dlen) memcpy(&w[2], data, dlen);
	printf("write 0x%02x:", REG_OPCODE);
	for (i = 1; i < dlen + 2; i++) printf(" %02x", w[i]);
	printf(" ; 0x%02x: 00\n", REG_OPCODE_END);
	if (dry) { printf("dry-run: nothing written\n"); return 0; }

	if (rdn(REG_UIC_INT, &intv, 1)) { perror("read UIC_INT"); return 3; }
	printf("uic_int_before=0x%02x (cleared)\n", intv);
	if (wrn(w, dlen + 2)) { perror("write opcode"); return 3; }
	if (dlen < 32 && wrn(end, 2)) { perror("write end"); return 3; }
	for (i = 0; i < 150; i++) {           /* up to ~1.5 s */
		nanosleep(&ts, NULL);
		waited = (i + 1) * 10;
		if (rdn(REG_UIC_INT, &intv, 1)) { perror("poll UIC_INT"); return 3; }
		if (intv & UIC_INT_APCMDRES) { got = 1; break; }
	}
	if (rdn(REG_OPCODE_RES, res, rlen + 1)) { perror("read reply"); return 3; }
	printf("reply 0x%02x:", REG_OPCODE_RES);
	for (i = 0; i < rlen + 1; i++) printf(" %02x", res[i]);
	printf("  (apcmdres=%d after %d ms, uic_int=0x%02x)\n", got, waited, intv);
	memcpy(last_reply, res, rlen + 1);
	if (res[0] != opcode) { fprintf(stderr, "reply echo 0x%02x != opcode 0x%02x\n", res[0], opcode); return 4; }
	return got ? 0 : 5;
}


#define CC1_ON  0x1F   /* CCSrcSnk | CCSnkSrc | CCDbgEn | CCAudEn | CCDetEn (read 2026-11-26) */
#define CC1_OFF 0x1E   /* same, CCDetEn = 0 */

static int cc1_read(uint8_t *v)
{
	int rc = mailbox(0x0B, NULL, 0, 1, 0);
	if (rc != 0 && rc != 5) return rc;
	if (last_reply[0] != 0x0B) return 4;
	*v = last_reply[1];
	return 0;
}

static int cc1_write(uint8_t v)
{
	if (v != CC1_ON && v != CC1_OFF) { fprintf(stderr, "REFUSE: CC Control 1 value 0x%02x\n", v); return 6; }
	int rc = mailbox(0x0C, &v, 1, 1, 0);
	return (rc == 5) ? 0 : rc;
}

static int cc1_restore(void)
{
	uint8_t v = 0; int i, rc;
	for (i = 0; i < 5; i++) {
		if ((rc = cc1_read(&v))) return rc;
		printf("cc_control1=0x%02x\n", v);
		if (v == CC1_ON) return 0;
		if (v != CC1_OFF) { fprintf(stderr, "REFUSE: unexpected CC Control 1 0x%02x\n", v); return 6; }
		cc1_write(CC1_ON);
		usleep(200 * 1000);
	}
	return 7;
}

static int cc_redetect(int dry)
{
	uint8_t v = 0; int rc, rc2;
	sigset_t blk, old;
	if ((rc = cc1_read(&v))) return rc;
	printf("cc_control1=0x%02x\n", v);
	if (v == CC1_OFF) { printf("detection was off: restoring only\n"); return cc1_restore(); }
	if (v != CC1_ON) { fprintf(stderr, "REFUSE: unexpected CC Control 1 0x%02x\n", v); return 6; }
	if (dry) { printf("dry-run: would write 0x0C 1e, wait 1 s, write 0x0C 1f, read back\n"); return 0; }
	sigemptyset(&blk); sigaddset(&blk, SIGINT); sigaddset(&blk, SIGTERM); sigaddset(&blk, SIGHUP);
	sigprocmask(SIG_BLOCK, &blk, &old);
	rc = cc1_write(CC1_OFF);
	printf("detection off (rc=%d)\n", rc);
	sleep(1);
	rc2 = cc1_restore();
	sigprocmask(SIG_SETMASK, &old, NULL);
	printf("restore rc=%d\n", rc2);
	return rc2 ? rc2 : rc;
}

int main(int argc, char **argv)
{
	int dry = 0, lk, rc;
	uint8_t d;

	if (argc >= 2 && !strcmp(argv[argc - 1], "--dry-run")) { dry = 1; argc--; }
	if (argc < 3) goto usage;
	fd = open(argv[1], O_RDWR);
	if (fd < 0) { perror(argv[1]); return 3; }
	lk = open("/run/x1q-usbc.lock", O_CREAT | O_RDWR, 0600);
	if (lk < 0 || flock(lk, LOCK_EX)) { perror("lock"); return 3; }

	if (!strcmp(argv[2], "status") && argc == 3)
		return do_status();
	if (!strcmp(argv[2], "ccctrl-read") && argc == 4) {
		int n = atoi(argv[3]);
		if (n < 1 || n > 3) goto usage;
		return mailbox((uint8_t)(0x0B + 2 * (n - 1)), NULL, 0, 1, dry);
	}
	if (!strcmp(argv[2], "ctrl1-read") && argc == 3)
		return mailbox(0x05, NULL, 0, 1, dry);
	if (!strcmp(argv[2], "usb2-connect") && argc == 3) {
		uint8_t v, w = 0x09;
		if ((rc = mailbox(0x05, NULL, 0, 1, 0)) && rc != 5) return rc;
		if (last_reply[0] != 0x05) return 4;
		v = last_reply[1];
		printf("ctrl1=0x%02x\n", v);
		if (v == 0x09) { printf("already connected\n"); return 0; }
		if (v != 0x3F) { fprintf(stderr, "REFUSE: CTRL1 0x%02x is not 0x3f\n", v); return 6; }
		if (dry) { printf("dry-run: would write opcode 0x06 data 0x09\n"); return 0; }
		rc = mailbox(0x06, &w, 1, 1, 0);
		if (rc && rc != 5) return rc;
		if ((rc = mailbox(0x05, NULL, 0, 1, 0)) && rc != 5) return rc;
		printf("ctrl1 after=0x%02x\n", last_reply[1]);
		return last_reply[1] == 0x09 ? 0 : 7;
	}
	if (!strcmp(argv[2], "pr-swap") && argc == 3) {
		d = 0x02;                      /* 0x01 DR_SWAP, 0x02 PR_SWAP, 0x04 manual: only 0x02 allowed */
		rc = mailbox(0x37, &d, 1, 1, dry);
		return rc;
	}
	if (!strcmp(argv[2], "manual-swap") && argc == 3) {
		d = 0x04;                      /* Type-C manual role swap */
		return mailbox(0x37, &d, 1, 1, dry);
	}
	if (!strcmp(argv[2], "cc-init") && argc == 3) {
		uint8_t v = 0;
		if ((rc = cc1_read(&v))) return rc;
		printf("cc_control1=0x%02x\n", v);
		if (v == CC1_ON) { printf("already 0x1f\n"); return 0; }
		if (v != 0x97) { fprintf(stderr, "REFUSE: CC Control 1 0x%02x is not 0x97\n", v); return 6; }
		if (dry) { printf("dry-run: would write opcode 0x0C data 0x1f\n"); return 0; }
		if ((rc = cc1_write(CC1_ON))) return rc;
		usleep(200 * 1000);
		if ((rc = cc1_read(&v))) return rc;
		printf("cc_control1 after=0x%02x\n", v);
		return v == CC1_ON ? 0 : 7;
	}
	if (!strcmp(argv[2], "block-reset") && argc == 3) {
		uint8_t m[4], b[2] = { 0x80, 0x0F };
		if (!rdn(0x0E, m, 4)) printf("masks before: %02x %02x %02x %02x\n", m[0], m[1], m[2], m[3]);
		if (dry) { printf("dry-run: would write reg 0x80 = 0x0F\n"); return 0; }
		if (wrn(b, 2)) { perror("write 0x80"); return 3; }
		usleep(100 * 1000);
		printf("block reset written (0x80=0x0F), waited 100 ms\n");
		usleep(400 * 1000);
		if (!rdn(0x0E, m, 4)) printf("masks after: %02x %02x %02x %02x\n", m[0], m[1], m[2], m[3]);
		return do_status();
	}
	if (!strcmp(argv[2], "samsung-init") && argc == 3) {
		uint8_t mb[5] = { 0x0E, 0x04, 0x20, 0x00, 0xF0 }, ui, v = 0, z = 0x00;
		if (dry) { printf("dry-run: masks 04 20 00 f0, read UIC_INT, op 0x54 00, op 0x0C 1f\n"); return 0; }
		if (wrn(mb, 5)) { perror("write masks"); return 3; }
		if (!rdn(REG_UIC_INT, &ui, 1)) printf("uic_int cleared (was 0x%02x)\n", ui);
		rc = mailbox(0x54, &z, 1, 1, 0);
		printf("op 0x54 rc=%d\n", rc);
		if ((rc = cc1_write(CC1_ON))) printf("cc1 write rc=%d\n", rc);
		usleep(200 * 1000);
		if (!cc1_read(&v)) printf("cc_control1 after=0x%02x\n", v);
		return do_status();
	}
	if (!strcmp(argv[2], "cc-redetect") && argc == 3)
		return cc_redetect(dry);
	if (!strcmp(argv[2], "cc-restore") && argc == 3) {
		if (dry) { printf("dry-run: would read CC Control 1 and write 0x1F only if it reads 0x1E\n"); return 0; }
		return cc1_restore();
	}
usage:
	fprintf(stderr, "usage: %s /dev/i2c-N status | ccctrl-read 1|2|3 | ctrl1-read | usb2-connect | pr-swap | manual-swap | cc-redetect | cc-restore | cc-init | block-reset | samsung-init  [--dry-run]\n", argv[0]);
	return 2;
}
