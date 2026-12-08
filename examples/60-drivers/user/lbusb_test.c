// SPDX-License-Identifier: BSD-3-Clause
/*
 * lbusb_test.c - sends buffers through /dev/lbusb0 (bulk OUT) and reads them
 * back from the Loopback gadget (bulk IN), with sizes chosen to hit the
 * short-packet / zero-length-packet cases, and measures the throughput.
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int roundtrip(int fd, size_t len, unsigned int seed)
{
	static unsigned char out[4096], in[4096];
	ssize_t w, r;
	size_t i;

	for (i = 0; i < len; i++)
		out[i] = (unsigned char)(seed + i * 13);
	w = write(fd, out, len);
	if (w < 0) {
		perror("write");
		return -1;
	}
	r = read(fd, in, sizeof(in));
	if (r < 0) {
		perror("read");
		return -1;
	}
	if ((size_t)r != len || memcmp(in, out, len)) {
		printf("%5zu bytes: wrote %zd, read %zd: MISMATCH\n", len, w, r);
		return -1;
	}
	return 0;
}

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "/dev/lbusb0";
	static const size_t sizes[] = { 14, 511, 512, 513, 1024, 4096 };
	struct timespec t0, t1;
	double s;
	unsigned int i;
	int fd = open(path, O_RDWR);

	if (fd < 0) {
		perror(path);
		return 1;
	}
	for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++)
		printf("%5zu bytes: %s\n", sizes[i],
		       roundtrip(fd, sizes[i], i) ? "FAILED" : "echoed OK");

	clock_gettime(CLOCK_MONOTONIC, &t0);
	for (i = 0; i < 500; i++)
		if (roundtrip(fd, 4096, i))
			return 1;
	clock_gettime(CLOCK_MONOTONIC, &t1);
	s = (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9;
	printf("500 x 4096-byte round trips: %.1f MB/s each way\n",
	       500 * 4096 / s / 1e6);
	close(fd);
	return 0;
}
