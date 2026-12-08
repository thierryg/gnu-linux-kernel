// SPDX-License-Identifier: BSD-3-Clause
/*
 * gpio_edge.c - wait for edges on one GPIO line with the raw GPIO v2
 * character-device ioctls (what libgpiod does underneath).
 *
 *   gpio_edge /dev/gpiochipN OFFSET COUNT
 *
 * GPIO_GET_CHIPINFO_IOCTL     -> chip name, label, number of lines
 * GPIO_V2_GET_LINEINFO_IOCTL  -> line name, consumer, flags
 * GPIO_V2_GET_LINE_IOCTL      -> request the line with both-edge detection;
 *                                returns a line fd to read events from
 * read(line_fd)               -> struct gpio_v2_line_event
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/gpio.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	struct gpio_v2_line_request req;
	struct gpio_v2_line_info info;
	struct gpiochip_info chip;
	struct gpio_v2_line_event ev;
	unsigned int offset, count, n = 0;
	int fd;

	if (argc != 4) {
		fprintf(stderr, "usage: %s /dev/gpiochipN OFFSET COUNT\n", argv[0]);
		return 2;
	}
	offset = strtoul(argv[2], NULL, 0);
	count = strtoul(argv[3], NULL, 0);

	fd = open(argv[1], O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		perror(argv[1]);
		return 1;
	}
	if (ioctl(fd, GPIO_GET_CHIPINFO_IOCTL, &chip) < 0) {
		perror("GPIO_GET_CHIPINFO_IOCTL");
		return 1;
	}
	printf("chip %s label \"%s\" lines %u\n", chip.name, chip.label,
	       chip.lines);

	memset(&info, 0, sizeof(info));
	info.offset = offset;
	if (ioctl(fd, GPIO_V2_GET_LINEINFO_IOCTL, &info) < 0) {
		perror("GPIO_V2_GET_LINEINFO_IOCTL");
		return 1;
	}
	printf("line %u name \"%s\" flags 0x%llx\n", offset, info.name,
	       (unsigned long long)info.flags);

	memset(&req, 0, sizeof(req));
	req.offsets[0] = offset;
	req.num_lines = 1;
	strcpy(req.consumer, "gpio_edge");
	req.config.flags = GPIO_V2_LINE_FLAG_INPUT |
			   GPIO_V2_LINE_FLAG_EDGE_RISING |
			   GPIO_V2_LINE_FLAG_EDGE_FALLING;
	if (ioctl(fd, GPIO_V2_GET_LINE_IOCTL, &req) < 0) {
		perror("GPIO_V2_GET_LINE_IOCTL");
		return 1;
	}
	printf("waiting for %u edges\n", count);
	fflush(stdout);

	while (n < count) {
		struct pollfd pfd = { .fd = req.fd, .events = POLLIN };
		int r = poll(&pfd, 1, 5000);

		if (r == 0) {
			fprintf(stderr, "timeout after %u events\n", n);
			return 1;
		}
		if (r < 0 || read(req.fd, &ev, sizeof(ev)) != sizeof(ev)) {
			perror("read event");
			return 1;
		}
		printf("event %u: %s offset %u seqno %u\n", ++n,
		       ev.id == GPIO_V2_LINE_EVENT_RISING_EDGE ? "rising" :
								  "falling",
		       ev.offset, ev.line_seqno);
	}
	close(req.fd);
	close(fd);
	return 0;
}
