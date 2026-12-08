// SPDX-License-Identifier: BSD-3-Clause
/*
 * ppdev_test.c - drive the parallel port from user space with ppdev
 * (/dev/parportN): claim, read the status lines, bit-bang a byte string
 * with STROBE, release. ppdev is itself a parport client (pardevice), so the
 * port is shared with kernel clients through the same claim/release.
 *
 *   ppdev_test /dev/parport0 "text"
 */
#include <fcntl.h>
#include <linux/parport.h>
#include <linux/ppdev.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	unsigned char st, ctl, d;
	const char *s;
	int fd, mode;

	if (argc < 3) {
		fprintf(stderr, "usage: %s /dev/parportN TEXT\n", argv[0]);
		return 2;
	}
	fd = open(argv[1], O_RDWR);
	if (fd < 0) {
		perror(argv[1]);
		return 1;
	}
	if (ioctl(fd, PPCLAIM)) {		/* blocks while another client holds it */
		perror("PPCLAIM");
		return 1;
	}
	if (ioctl(fd, PPGETMODE, &mode) == 0)
		printf("mode: 0x%x%s\n", mode, mode == IEEE1284_MODE_COMPAT ? " (compat)" : "");
	ioctl(fd, PPRSTATUS, &st);
	printf("status: 0x%02x (BUSY line %s)\n", st,
	       st & PARPORT_STATUS_BUSY ? "low: ready" : "high: busy");
	ctl = PARPORT_CONTROL_INIT | PARPORT_CONTROL_SELECT;
	ioctl(fd, PPWCONTROL, &ctl);
	for (s = argv[2]; *s; s++) {
		d = (unsigned char)*s;
		ioctl(fd, PPWDATA, &d);
		ctl |= PARPORT_CONTROL_STROBE;		/* STROBE pulse */
		ioctl(fd, PPWCONTROL, &ctl);
		ctl &= ~PARPORT_CONTROL_STROBE;
		ioctl(fd, PPWCONTROL, &ctl);
	}
	d = '\n';
	ioctl(fd, PPWDATA, &d);
	ctl |= PARPORT_CONTROL_STROBE;
	ioctl(fd, PPWCONTROL, &ctl);
	ctl &= ~PARPORT_CONTROL_STROBE;
	ioctl(fd, PPWCONTROL, &ctl);
	ioctl(fd, PPRCONTROL, &ctl);
	printf("control: 0x%02x, sent %zu bytes\n", ctl, strlen(argv[2]) + 1);
	ioctl(fd, PPRELEASE);
	close(fd);
	return 0;
}
