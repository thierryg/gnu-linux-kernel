// SPDX-License-Identifier: BSD-3-Clause
/*
 * i2c_smbus.c - talk to an I2C chip from user space through i2c-dev
 * (/dev/i2c-N): I2C_FUNCS, I2C_SLAVE(_FORCE), and SMBus transfers with the
 * raw I2C_SMBUS ioctl (what i2cget/i2cset and libi2c do underneath).
 *
 *   i2c_smbus /dev/i2c-N ADDR
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int smbus_read_byte_data(int fd, unsigned char reg)
{
	union i2c_smbus_data d;
	struct i2c_smbus_ioctl_data args = {
		.read_write = I2C_SMBUS_READ, .command = reg,
		.size = I2C_SMBUS_BYTE_DATA, .data = &d,
	};

	return ioctl(fd, I2C_SMBUS, &args) ? -errno : d.byte;
}

int main(int argc, char **argv)
{
	unsigned long funcs;
	int fd, addr, reg;

	if (argc < 3)
		return 2;
	fd = open(argv[1], O_RDWR);
	addr = strtol(argv[2], NULL, 0);
	if (fd < 0 || ioctl(fd, I2C_FUNCS, &funcs)) {
		perror(argv[1]);
		return 1;
	}
	printf("adapter functionality: 0x%08lx (I2C %s, SMBus byte data %s, word data %s)\n",
	       funcs, funcs & I2C_FUNC_I2C ? "yes" : "no",
	       funcs & I2C_FUNC_SMBUS_READ_BYTE_DATA ? "yes" : "no",
	       funcs & I2C_FUNC_SMBUS_READ_WORD_DATA ? "yes" : "no");
	/* A kernel driver owns the address: I2C_SLAVE fails with EBUSY. */
	if (ioctl(fd, I2C_SLAVE, addr) < 0) {
		printf("I2C_SLAVE 0x%02x: %s -> using I2C_SLAVE_FORCE\n", addr, strerror(errno));
		if (ioctl(fd, I2C_SLAVE_FORCE, addr) < 0) {
			perror("I2C_SLAVE_FORCE");
			return 1;
		}
	}
	for (reg = 0; reg <= 3; reg++)
		printf("reg 0x%02x = 0x%02x\n", reg, smbus_read_byte_data(fd, reg));
	printf("reg 0x0f = 0x%02x (WHO_AM_I)\n", smbus_read_byte_data(fd, 0x0f));
	close(fd);
	return 0;
}
