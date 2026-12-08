// SPDX-License-Identifier: BSD-3-Clause
/*
 * sdkedu_test.c - exercise /dev/sdkeduN: factorial ioctl, read()/write()
 * through streaming DMA, mmap() of the coherent buffer + DMA ioctls, stats.
 *
 *   sdkedu_test /dev/sdkedu0
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "sdkedu.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAILED: %s (line %d)\n", #c, __LINE__); \
			fails++; } } while (0)

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "/dev/sdkedu0";
	static char in[SDKEDU_BUF_SIZE], out[SDKEDU_BUF_SIZE];
	struct sdkedu_stats st;
	struct sdkedu_dma d;
	unsigned char *map;
	__u32 n, expect = 1;
	int fd, i;

	setvbuf(stdout, NULL, _IOLBF, 0);
	fd = open(path, O_RDWR);
	if (fd < 0) {
		perror(path);
		return 1;
	}

	/* 1. The factorial unit, interrupt-driven. */
	for (i = 0; i <= 12; i++) {
		n = i;
		if (i)
			expect *= i;
		CHECK(ioctl(fd, SDKEDU_IOC_FACTORIAL, &n) == 0);
		CHECK(n == expect);
		if (i == 5 || i == 12)
			printf("%d! = %u\n", i, n);
	}

	/* 2. write() then read() back: two streaming DMA transfers each way. */
	for (i = 0; i < SDKEDU_BUF_SIZE; i++)
		out[i] = (char)(i * 7 + 3);
	CHECK(pwrite(fd, out, sizeof(out), 0) == sizeof(out));
	CHECK(pread(fd, in, sizeof(in), 0) == sizeof(in));
	CHECK(memcmp(in, out, sizeof(in)) == 0);
	printf("write+read 4096 bytes through the device buffer: %s\n",
	       memcmp(in, out, sizeof(in)) ? "MISMATCH" : "identical");
	CHECK(pwrite(fd, "edu", 3, 100) == 3);
	CHECK(pread(fd, in, 5, 99) == 5);
	printf("bytes 99..103: %02x '%c%c%c' %02x\n", (unsigned char)in[0], in[1],
	       in[2], in[3], (unsigned char)in[4]);
	CHECK(pread(fd, in, 10, SDKEDU_BUF_SIZE) == 0);		/* EOF */
	errno = 0;
	CHECK(pwrite(fd, in, 1, SDKEDU_BUF_SIZE) == -1 && errno == ENOSPC);

	/* 3. Coherent buffer: user space writes it, the device DMAs from it. */
	map = mmap(NULL, SDKEDU_BUF_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	CHECK(map != MAP_FAILED);
	if (map == MAP_FAILED)
		return 1;
	strcpy((char *)map + 512, "written through mmap");
	d.offset = 512;
	d.len = 64;
	CHECK(ioctl(fd, SDKEDU_IOC_DMA_TO_DEV, &d) == 0);
	CHECK(pread(fd, in, 21, 512) == 21);
	printf("device buffer at 512 after DMA from the mmap()ed buffer: %s\n", in);
	CHECK(!strcmp(in, "written through mmap"));
	/* and back: device -> coherent buffer, seen at once by user space */
	memset(map, 0, SDKEDU_BUF_SIZE);
	d.offset = 0;
	d.len = SDKEDU_BUF_SIZE;
	CHECK(ioctl(fd, SDKEDU_IOC_DMA_FROM_DEV, &d) == 0);
	printf("mmap()ed buffer after DMA from the device: [512] = %s\n", map + 512);
	CHECK(!strcmp((char *)map + 512, "written through mmap"));
	CHECK(map[0] == (unsigned char)out[0]);
	d.offset = 4000;
	d.len = 200;
	errno = 0;
	CHECK(ioctl(fd, SDKEDU_IOC_DMA_TO_DEV, &d) == -1 && errno == EINVAL);
	munmap(map, SDKEDU_BUF_SIZE);

	CHECK(ioctl(fd, SDKEDU_IOC_GET_STATS, &st) == 0);
	printf("stats: irqs=%llu dma_bytes=%llu factorials=%u irq_type=%s\n",
	       (unsigned long long)st.irqs, (unsigned long long)st.dma_bytes,
	       st.factorials, st.irq_type == 2 ? "MSI-X" : st.irq_type ? "MSI" : "INTx");
	CHECK(st.irqs >= 13 + 6);
	close(fd);
	printf("%s\n", fails ? "FAIL" : "PASS");
	return fails ? 1 : 0;
}
