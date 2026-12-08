// SPDX-License-Identifier: BSD-3-Clause
/*
 * sdkhid_hidraw - talk to any HID device through /dev/hidrawN (the raw
 * report interface, independent of the kernel driver's input mapping).
 *   sdkhid_hidraw DEV info               bus/VID/PID, name, report descriptor
 *   sdkhid_hidraw DEV getfeature ID      HIDIOCGFEATURE
 *   sdkhid_hidraw DEV setfeature ID VAL  HIDIOCSFEATURE (2-byte report)
 *   sdkhid_hidraw DEV read N MS          read N input reports (timeout MS)
 */
#include <fcntl.h>
#include <linux/hidraw.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	struct hidraw_report_descriptor rd;
	struct hidraw_devinfo info;
	unsigned char buf[64];
	char name[128] = "";
	int fd, size, r;

	if (argc < 3) {
		fprintf(stderr,
			"usage: %s /dev/hidrawN info|getfeature|setfeature|read\n",
			argv[0]);
		return 2;
	}
	fd = open(argv[1], O_RDWR);
	if (fd < 0) {
		perror(argv[1]);
		return 1;
	}
	if (!strcmp(argv[2], "info")) {
		ioctl(fd, HIDIOCGRAWINFO, &info);
		ioctl(fd, HIDIOCGRAWNAME(sizeof(name)), name);
		printf("bus 0x%04x vid 0x%04hx pid 0x%04hx name \"%s\"\n", info.bustype,
		       (unsigned short)info.vendor, (unsigned short)info.product, name);
		ioctl(fd, HIDIOCGRDESCSIZE, &size);
		rd.size = size;
		if (ioctl(fd, HIDIOCGRDESC, &rd) < 0) {
			perror("HIDIOCGRDESC");
			return 1;
		}
		printf("report descriptor, %d bytes (as parsed, after fixup):\n", size);
		for (int i = 0; i < size; i++)
			printf("%02x%s", rd.value[i],
			       (i % 16 == 15 || i == size - 1) ? "\n" : " ");
	} else if (!strcmp(argv[2], "getfeature") && argc > 3) {
		buf[0] = atoi(argv[3]);
		r = ioctl(fd, HIDIOCGFEATURE(sizeof(buf)), buf);
		if (r < 0) {
			perror("HIDIOCGFEATURE");
			return 1;
		}
		printf("feature report %u: %d bytes:", buf[0], r);
		for (int i = 0; i < r; i++)
			printf(" %02x", buf[i]);
		printf("\n");
	} else if (!strcmp(argv[2], "setfeature") && argc > 4) {
		buf[0] = atoi(argv[3]);
		buf[1] = atoi(argv[4]);
		r = ioctl(fd, HIDIOCSFEATURE(2), buf);
		if (r < 0) {
			perror("HIDIOCSFEATURE");
			return 1;
		}
		printf("feature report %u set to %u\n", buf[0], buf[1]);
	} else if (!strcmp(argv[2], "read") && argc > 4) {
		struct pollfd p = { .fd = fd, .events = POLLIN };
		int n = atoi(argv[3]);

		while (n-- > 0 && poll(&p, 1, atoi(argv[4])) > 0) {
			r = read(fd, buf, sizeof(buf));
			if (r < 0)
				break;
			printf("input report:");
			for (int i = 0; i < r; i++)
				printf(" %02x", buf[i]);
			printf("\n");
		}
	} else {
		fprintf(stderr, "bad command\n");
		return 2;
	}
	close(fd);
	return 0;
}
