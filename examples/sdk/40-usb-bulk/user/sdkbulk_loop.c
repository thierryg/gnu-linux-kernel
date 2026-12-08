// SPDX-License-Identifier: BSD-3-Clause
/*
 * sdkbulk_loop - user-space test of the sdkbulk driver against a loopback
 * gadget (what goes out on bulk OUT comes back on bulk IN).
 *
 *   sdkbulk_loop DEV sizes          write+read+compare transfers of tricky sizes
 *   sdkbulk_loop DEV bench MB       throughput: pipelined 4000-byte blocks
 *   sdkbulk_loop DEV timeout        read() with nothing to receive
 *   sdkbulk_loop DEV hold           block in read() until the device goes away
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static void fill(unsigned char *b, size_t n, unsigned int seed)
{
	for (size_t i = 0; i < n; i++)
		b[i] = (unsigned char)(seed * 31 + i * 7);
}

/* read exactly n bytes (several read() calls: one per received transfer) */
static int read_all(int fd, unsigned char *b, size_t n)
{
	size_t got = 0;

	while (got < n) {
		ssize_t r = read(fd, b + got, n - got);

		if (r < 0) {
			perror("read");
			return -1;
		}
		got += r;
	}
	return 0;
}

static int test_sizes(int fd)
{
	/* around wMaxPacketSize (512 at high speed) and the gadget's 4096 buffer */
	static const size_t sizes[] = { 1, 64, 511, 512, 513, 1024, 4000, 4096, 6000 };
	unsigned char out[8192], in[8192];
	int fails = 0;

	for (unsigned int i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
		size_t n = sizes[i];

		fill(out, n, i);
		memset(in, 0, n);
		if (write(fd, out, n) != (ssize_t)n) {
			perror("write");
			return 1;
		}
		if (read_all(fd, in, n))
			return 1;
		printf("  %5zu bytes: %s\n", n, memcmp(in, out, n) ? "MISMATCH" : "ok");
		fails += !!memcmp(in, out, n);
	}
	return fails ? 1 : 0;
}

static int bench(int fd, int mb)
{
	enum { BLK = 4000, BATCH = 16 };	/* the gadget queues 32 requests */
	static unsigned char out[BLK * BATCH], in[BLK * BATCH];
	long total = (long)mb << 20, done = 0;
	struct timespec t0, t1;
	double s;

	fill(out, sizeof(out), 1);
	clock_gettime(CLOCK_MONOTONIC, &t0);
	while (done < total) {
		for (int i = 0; i < BATCH; i++)
			if (write(fd, out + i * BLK, BLK) != BLK) {
				perror("write");
				return 1;
			}
		if (read_all(fd, in, sizeof(in)))
			return 1;
		if (memcmp(in, out, sizeof(in))) {
			fprintf(stderr, "data mismatch\n");
			return 1;
		}
		done += sizeof(in);
	}
	clock_gettime(CLOCK_MONOTONIC, &t1);
	s = (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9;
	/* the rate depends on the host: print the volume, not the timing */
	printf("  looped back %ld KiB in %d-byte writes, %d per batch: data ok\n",
	       done >> 10, BLK, BATCH);
	fprintf(stderr, "  (%.1f MB/s on this run)\n", done / s / 1e6);
	return 0;
}

int main(int argc, char **argv)
{
	unsigned char b[512];
	ssize_t r;
	int fd, ret;

	if (argc < 3) {
		fprintf(stderr, "usage: %s DEV sizes|bench MB|timeout|hold\n", argv[0]);
		return 2;
	}
	fd = open(argv[1], O_RDWR);
	if (fd < 0) {
		perror(argv[1]);
		return 1;
	}
	if (!strcmp(argv[2], "sizes")) {
		ret = test_sizes(fd);
	} else if (!strcmp(argv[2], "bench")) {
		ret = bench(fd, argc > 3 ? atoi(argv[3]) : 4);
	} else if (!strcmp(argv[2], "timeout") || !strcmp(argv[2], "hold")) {
		r = read(fd, b, sizeof(b));
		printf("  read() = %zd (%s)\n", r, r < 0 ? strerror(errno) : "data");
		if (!strcmp(argv[2], "hold")) {
			usleep(500000);	/* let the kernel finish the disconnect */
			r = write(fd, b, 1);
			printf("  write() = %zd (%s)\n", r,
			       r < 0 ? strerror(errno) : "ok");
		}
		ret = r < 0 ? 0 : 1;
	} else {
		fprintf(stderr, "unknown command %s\n", argv[2]);
		ret = 2;
	}
	if (close(fd))
		perror("close");
	return ret;
}
