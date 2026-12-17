// SPDX-License-Identifier: GPL-2.0-only
/*
 * i2c-read-words (Claude): READ-ONLY dump of 16-bit little-endian registers.
 * Each transaction is: [write 1 byte register pointer] + [read 2 bytes].
 * It never writes register data. For MAX17047-family fuel gauges.
 *
 * usage: i2c-read-words /dev/i2c-N ADDR REG [REG...]
 * output: one line per register "reg=0xRR raw=0xHHLL dec=N" or "reg=0xRR err".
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

int main(int argc, char **argv)
{
	unsigned long addr;
	int fd, i;

	if (argc < 4) {
		fprintf(stderr, "usage: %s /dev/i2c-N ADDR REG [REG...]\n", argv[0]);
		return 2;
	}
	addr = strtoul(argv[2], NULL, 0);
	if (addr > 0x7f)
		return 2;
	fd = open(argv[1], O_RDWR);
	if (fd < 0) {
		fprintf(stderr, "open %s: %s\n", argv[1], strerror(errno));
		return 1;
	}
	for (i = 3; i < argc; i++) {
		unsigned long r = strtoul(argv[i], NULL, 0);
		uint8_t reg = (uint8_t)r, buf[2] = { 0, 0 };
		struct i2c_msg msgs[2] = {
			{ .addr = (uint16_t)addr, .flags = 0, .len = 1, .buf = &reg },
			{ .addr = (uint16_t)addr, .flags = I2C_M_RD, .len = 2, .buf = buf },
		};
		struct i2c_rdwr_ioctl_data data = { .msgs = msgs, .nmsgs = 2 };

		if (r > 0xff || ioctl(fd, I2C_RDWR, &data) < 0)
			printf("reg=0x%02lx err\n", r);
		else
			printf("reg=0x%02x raw=0x%04x dec=%u\n", reg, (unsigned)(buf[0] | (buf[1] << 8)), (unsigned)(buf[0] | (buf[1] << 8)));
	}
	close(fd);
	return 0;
}
