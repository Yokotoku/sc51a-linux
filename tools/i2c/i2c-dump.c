// SPDX-License-Identifier: GPL-2.0-only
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

static int read_reg(int fd, uint8_t addr, uint8_t reg, uint8_t *val)
{
	struct i2c_msg msgs[2];
	uint8_t buf;
	struct i2c_rdwr_ioctl_data data;

	msgs[0].addr = addr;
	msgs[0].flags = 0;
	msgs[0].len = 1;
	msgs[0].buf = &reg;
	msgs[1].addr = addr;
	msgs[1].flags = I2C_M_RD;
	msgs[1].len = 1;
	msgs[1].buf = &buf;

	data.msgs = msgs;
	data.nmsgs = 2;
	if (ioctl(fd, I2C_RDWR, &data) < 0)
		return -1;
	*val = buf;
	return 0;
}

int main(int argc, char **argv)
{
	const char *dev;
	unsigned long addr, start, end, reg;
	uint8_t val;
	int fd, ret;

	if (argc < 3 || argc > 5) {
		fprintf(stderr, "usage: %s /dev/i2c-N ADDR [START [END]]\n", argv[0]);
		return 2;
	}

	dev = argv[1];
	addr = strtoul(argv[2], NULL, 0);
	start = argc > 3 ? strtoul(argv[3], NULL, 0) : 0x00;
	end = argc > 4 ? strtoul(argv[4], NULL, 0) : 0xff;

	if (addr > 0x7f || start > 0xff || end > 0xff || start > end) {
		fprintf(stderr, "invalid address/range\n");
		return 2;
	}

	fd = open(dev, O_RDWR);
	if (fd < 0) {
		fprintf(stderr, "open %s: %s\n", dev, strerror(errno));
		return 1;
	}

	if (ioctl(fd, I2C_SLAVE, addr) < 0) {
		fprintf(stderr, "I2C_SLAVE 0x%02lx: %s\n", addr, strerror(errno));
		close(fd);
		return 1;
	}

	printf("I2C-DUMP dev=%s addr=0x%02lx start=0x%02lx end=0x%02lx\n",
	       dev, addr, start, end);

	for (reg = start; reg <= end; reg++) {
		if ((reg & 0x0f) == 0)
			printf("%02lx:", reg);
		ret = read_reg(fd, (uint8_t)addr, (uint8_t)reg, &val);
		if (ret < 0)
			printf(" ERR");
		else
			printf(" %02x", val);
		if ((reg & 0x0f) == 0x0f || reg == end)
			printf("\n");
	}

	close(fd);
	return 0;
}
