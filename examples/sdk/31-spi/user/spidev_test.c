// SPDX-License-Identifier: BSD-3-Clause
/*
 * spidev_test.c - talk to an SPI chip from user space through spidev:
 * SPI_IOC_RD/WR_MODE, MAX_SPEED, and SPI_IOC_MESSAGE(n) full-duplex
 * transfers (CS held across the transfers of one message).
 *
 *   spidev_test /dev/spidevB.C
 */
#include <fcntl.h>
#include <linux/spi/spidev.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int xfer(int fd, uint8_t *tx, uint8_t *rx, unsigned int len)
{
	struct spi_ioc_transfer t = {
		.tx_buf = (uintptr_t)tx,
		.rx_buf = (uintptr_t)rx,
		.len = len,
		.speed_hz = 500000,
		.bits_per_word = 8,
	};

	return ioctl(fd, SPI_IOC_MESSAGE(1), &t);
}

int main(int argc, char **argv)
{
	uint8_t tx[8], rx[8], mode = 0;
	uint32_t speed = 0;
	int fd, fails = 0;

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (argc < 2) {
		fprintf(stderr, "usage: %s /dev/spidevB.C\n", argv[0]);
		return 2;
	}
	fd = open(argv[1], O_RDWR);
	if (fd < 0) {
		perror(argv[1]);
		return 1;
	}
	ioctl(fd, SPI_IOC_RD_MODE, &mode);
	ioctl(fd, SPI_IOC_RD_MAX_SPEED_HZ, &speed);
	printf("mode %u, max speed %u Hz\n", mode, speed);

	/* Read WHO_AM_I: command byte 0x80|0x0f, then one dummy byte. */
	memset(tx, 0, sizeof(tx));
	tx[0] = 0x80 | 0x0f;
	if (xfer(fd, tx, rx, 2) < 0)
		perror("SPI_IOC_MESSAGE");
	printf("WHO_AM_I: rx = %02x %02x\n", rx[0], rx[1]);
	fails += rx[1] != 0x6b;

	/* Write 4 registers from 0x40, then read them back (auto-increment). */
	memcpy(tx, "\x40\xde\xad\xbe\xef", 5);
	xfer(fd, tx, rx, 5);
	memset(tx, 0, sizeof(tx));
	tx[0] = 0x80 | 0x40;
	xfer(fd, tx, rx, 5);
	printf("regs 0x40..0x43: %02x %02x %02x %02x\n", rx[1], rx[2], rx[3], rx[4]);
	fails += memcmp(rx + 1, "\xde\xad\xbe\xef", 4) != 0;
	close(fd);
	printf("%s\n", fails ? "FAIL" : "PASS");
	return fails ? 1 : 0;
}
