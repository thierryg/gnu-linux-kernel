// SPDX-License-Identifier: BSD-3-Clause
/*
 * uevent_listen.c - prints the kernel's uevents (kobject_uevent()) received on
 * a NETLINK_KOBJECT_UEVENT socket, the same messages systemd-udevd reads.
 *
 *   uevent_listen [-t SECONDS] [-s SUBSYSTEM]
 *
 * Each message is "ACTION@DEVPATH\0KEY=VALUE\0KEY=VALUE\0...". Group 1 is the
 * kernel's multicast group (udevd re-broadcasts processed events on group 2,
 * with a "libudev" header instead).
 */
#include <linux/netlink.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	struct sockaddr_nl sa = {
		.nl_family = AF_NETLINK,
		.nl_groups = 1,			/* kernel uevents */
	};
	const char *subsys = NULL;
	char buf[8192];
	int timeout = 10, fd, opt;
	time_t end;

	while ((opt = getopt(argc, argv, "t:s:")) != -1) {
		if (opt == 't')
			timeout = atoi(optarg);
		else if (opt == 's')
			subsys = optarg;
	}
	fd = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC, NETLINK_KOBJECT_UEVENT);
	if (fd < 0 || bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
		perror("netlink");
		return 1;
	}
	printf("listening for %d s%s%s\n", timeout, subsys ? ", subsystem " : "",
	       subsys ? subsys : "");
	fflush(stdout);
	end = time(NULL) + timeout;
	while (time(NULL) < end) {
		struct pollfd p = { .fd = fd, .events = POLLIN };
		char match[80];
		ssize_t n, off;

		if (poll(&p, 1, 200) <= 0)
			continue;
		n = recv(fd, buf, sizeof(buf) - 1, 0);
		if (n <= 0)
			continue;
		buf[n] = '\0';
		if (subsys) {
			snprintf(match, sizeof(match), "SUBSYSTEM=%s", subsys);
			for (off = 0; off < n; off += strlen(buf + off) + 1)
				if (!strcmp(buf + off, match))
					break;
			if (off >= n)
				continue;
		}
		printf("%s\n", buf);			/* ACTION@DEVPATH */
		for (off = strlen(buf) + 1; off < n; off += strlen(buf + off) + 1)
			printf("    %s\n", buf + off);
		fflush(stdout);
	}
	close(fd);
	return 0;
}
