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

#define MAX77705_ADDR		0x25
#define REG_OPCODE		0x21
#define REG_OPCODE_END		0x41
#define REG_OPCODE_RES		0x51

static int write_reg(int fd, uint8_t addr, uint8_t reg, const uint8_t *buf, int len)
{
	struct i2c_msg msg;
	struct i2c_rdwr_ioctl_data data;
	uint8_t tmp[64];

	if (len < 0 || len > (int)sizeof(tmp) - 1)
		return -1;
	tmp[0] = reg;
	if (len)
		memcpy(&tmp[1], buf, len);

	msg.addr = addr;
	msg.flags = 0;
	msg.len = len + 1;
	msg.buf = tmp;

	data.msgs = &msg;
	data.nmsgs = 1;
	return ioctl(fd, I2C_RDWR, &data) < 0 ? -1 : 0;
}

static int read_regs(int fd, uint8_t addr, uint8_t reg, uint8_t *buf, int len)
{
	struct i2c_msg msgs[2];
	struct i2c_rdwr_ioctl_data data;

	msgs[0].addr = addr;
	msgs[0].flags = 0;
	msgs[0].len = 1;
	msgs[0].buf = &reg;
	msgs[1].addr = addr;
	msgs[1].flags = I2C_M_RD;
	msgs[1].len = len;
	msgs[1].buf = buf;

	data.msgs = msgs;
	data.nmsgs = 2;
	return ioctl(fd, I2C_RDWR, &data) < 0 ? -1 : 0;
}

static void hexdump(const char *tag, const uint8_t *buf, int len)
{
	int i;

	printf("%s:", tag);
	for (i = 0; i < len; i++)
		printf(" %02x", buf[i]);
	printf("\n");
}

static int cmd_read(int fd, uint8_t addr, unsigned long opcode, int len)
{
	uint8_t cmd = (uint8_t)opcode;
	uint8_t zero = 0;
	uint8_t out[33];
	int i;

	if (write_reg(fd, addr, REG_OPCODE, &cmd, 1) < 0)
		return -1;
	if (write_reg(fd, addr, REG_OPCODE_END, &zero, 1) < 0)
		return -1;

	memset(out, 0, sizeof(out));
	for (i = 0; i < 100; i++) {
		usleep(5000);
		if (read_regs(fd, addr, REG_OPCODE_RES, out, len + 1) < 0)
			return -1;
		if (out[0] == opcode)
			break;
	}

	printf("I2C-CMD read addr=0x%02x opcode=0x%02lx len=%d tries=%d\n",
	       addr, opcode, len, i + 1);
	hexdump("response", out, len + 1);
	return out[0] == opcode ? 0 : 3;
}

static int cmd_write(int fd, uint8_t addr, unsigned long opcode, unsigned long value)
{
	uint8_t cmd[2];
	uint8_t zero = 0;

	cmd[0] = (uint8_t)opcode;
	cmd[1] = (uint8_t)value;

	if (write_reg(fd, addr, REG_OPCODE, cmd, 2) < 0)
		return -1;
	if (write_reg(fd, addr, REG_OPCODE_END, &zero, 1) < 0)
		return -1;

	usleep(20000);
	printf("I2C-CMD write addr=0x%02x opcode=0x%02lx value=0x%02lx\n",
	       addr, opcode, value);
	return 0;
}

int main(int argc, char **argv)
{
	const char *dev;
	unsigned long addr, opcode, value;
	int fd, ret, len;

	if (argc < 5 || argc > 6) {
		fprintf(stderr,
			"usage: %s /dev/i2c-N ADDR read OPCODE [LEN]\n"
			"       %s /dev/i2c-N ADDR write OPCODE DATA\n",
			argv[0], argv[0]);
		return 2;
	}

	dev = argv[1];
	addr = strtoul(argv[2], NULL, 0);
	opcode = strtoul(argv[4], NULL, 0);

	if (addr > 0x7f || opcode > 0xff) {
		fprintf(stderr, "invalid address/opcode\n");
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

	if (!strcmp(argv[3], "read")) {
		len = argc > 5 ? atoi(argv[5]) : 1;
		if (len < 0 || len > 32) {
			fprintf(stderr, "invalid length\n");
			close(fd);
			return 2;
		}
		ret = cmd_read(fd, (uint8_t)addr, opcode, len);
	} else if (!strcmp(argv[3], "write")) {
		if (argc != 6) {
			fprintf(stderr, "write requires DATA\n");
			close(fd);
			return 2;
		}
		value = strtoul(argv[5], NULL, 0);
		if (value > 0xff) {
			fprintf(stderr, "invalid data\n");
			close(fd);
			return 2;
		}
		ret = cmd_write(fd, (uint8_t)addr, opcode, value);
	} else {
		fprintf(stderr, "mode must be read or write\n");
		close(fd);
		return 2;
	}

	close(fd);
	return ret < 0 ? 1 : ret;
}
