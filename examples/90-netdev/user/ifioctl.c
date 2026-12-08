// SPDX-License-Identifier: BSD-3-Clause
/*
 * ifioctl.c - ask the kernel for an interface's flags with the old
 *             SIOCGIFFLAGS ioctl (what ifconfig does).
 *
 * If the interface does not exist, dev_ioctl() calls dev_load(), which
 * calls request_module("netdev-%s"): the kernel runs modprobe, which can
 * load a driver declaring MODULE_ALIAS("netdev-<name>").
 */
#include <net/if.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	struct ifreq ifr;
	int fd;

	if (argc != 2) {
		fprintf(stderr, "usage: %s IFNAME\n", argv[0]);
		return 2;
	}
	fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd < 0) {
		perror("socket");
		return 1;
	}
	memset(&ifr, 0, sizeof(ifr));
	strncpy(ifr.ifr_name, argv[1], IFNAMSIZ - 1);
	if (ioctl(fd, SIOCGIFFLAGS, &ifr) < 0) {
		perror("SIOCGIFFLAGS");
		return 1;
	}
	printf("%s: flags=%#x%s%s\n", ifr.ifr_name, ifr.ifr_flags,
	       ifr.ifr_flags & IFF_UP ? " UP" : "",
	       ifr.ifr_flags & IFF_RUNNING ? " RUNNING" : "");
	close(fd);
	return 0;
}
