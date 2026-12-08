// SPDX-License-Identifier: BSD-3-Clause
/*
 * ring_ioctl.c - command-line front end to the ring driver's ioctls, and a
 * decoder of ioctl numbers (direction, type, number, size).
 *
 *   ring_ioctl DEV size|count|reset|stats|setsize N|decode
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "../ring/ring_ioctl.h"

static void decode(const char *name, unsigned long cmd)
{
	static const char *dir[] = { "none", "write", "read", "read|write" };

	printf("%-15s 0x%08lx dir=%-10s type='%c' nr=%lu size=%lu\n", name, cmd,
	       dir[_IOC_DIR(cmd)], (int)_IOC_TYPE(cmd), _IOC_NR(cmd),
	       _IOC_SIZE(cmd));
}

int main(int argc, char **argv)
{
	struct ring_stats st;
	__u32 v;
	int fd;

	if (argc < 3) {
		fprintf(stderr, "usage: %s DEV size|count|reset|stats|setsize N|decode\n",
			argv[0]);
		return 2;
	}
	if (!strcmp(argv[2], "decode")) {
		decode("RING_IOCRESET", RING_IOCRESET);
		decode("RING_IOCGSIZE", RING_IOCGSIZE);
		decode("RING_IOCGCOUNT", RING_IOCGCOUNT);
		decode("RING_IOCGSTATS", RING_IOCGSTATS);
		decode("RING_IOCSSIZE", RING_IOCSSIZE);
		return 0;
	}
	fd = open(argv[1], O_RDWR);
	if (fd < 0) {
		perror(argv[1]);
		return 1;
	}
	if (!strcmp(argv[2], "size") && !ioctl(fd, RING_IOCGSIZE, &v))
		printf("size %u\n", v);
	else if (!strcmp(argv[2], "count") && !ioctl(fd, RING_IOCGCOUNT, &v))
		printf("count %u\n", v);
	else if (!strcmp(argv[2], "reset") && !ioctl(fd, RING_IOCRESET))
		printf("reset\n");
	else if (!strcmp(argv[2], "stats") && !ioctl(fd, RING_IOCGSTATS, &st))
		printf("in %llu out %llu read_waits %u write_waits %u\n",
		       (unsigned long long)st.bytes_in,
		       (unsigned long long)st.bytes_out, st.read_waits,
		       st.write_waits);
	else if (!strcmp(argv[2], "setsize") && argc > 3 &&
		 (v = strtoul(argv[3], NULL, 0), !ioctl(fd, RING_IOCSSIZE, &v)))
		printf("size set to %u\n", v);
	else {
		perror(argv[2]);
		return 1;
	}
	close(fd);
	return 0;
}
