// SPDX-License-Identifier: BSD-3-Clause
/* bench.c - cost of one read(fd, buf, 1) on /dev/zero, in ns (best of 5 runs of N).
 * Used to measure the overhead that a probe on the read path adds.
 * usage: bench [N]
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

static double now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1e9 + ts.tv_nsec;
}

int main(int argc, char **argv)
{
	long n = argc > 1 ? atol(argv[1]) : 500000, i;
	int fd = open("/dev/zero", O_RDONLY), r;
	double best = 1e18, t;
	char c;

	if (fd < 0) return 1;
	for (r = 0; r < 5; r++) {
		t = now();
		for (i = 0; i < n; i++)
			if (read(fd, &c, 1) != 1) return 1;
		t = (now() - t) / n;
		if (t < best) best = t;
	}
	printf("%.0f ns per read()\n", best);
	return 0;
}
