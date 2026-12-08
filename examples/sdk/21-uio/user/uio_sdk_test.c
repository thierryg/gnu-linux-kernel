// SPDX-License-Identifier: BSD-3-Clause
/*
 * uio_sdk_test.c - user-space driver for the sdkuio device: finds its
 * /dev/uioN by name in sysfs, mmap()s both regions, and handles 5 interrupts
 * with the unmask (write 1) / wait (read) protocol.
 */
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

struct sdkuio_regs {		/* same layout as the kernel stub */
	uint32_t seq;
	uint32_t irq_enabled;
	uint64_t timestamp_ns;
	uint32_t buf_fill;
};

static int sysfs_read(const char *path, char *buf, size_t len)
{
	FILE *f = fopen(path, "r");

	if (!f || !fgets(buf, len, f)) {
		if (f)
			fclose(f);
		return -1;
	}
	fclose(f);
	buf[strcspn(buf, "\n")] = 0;
	return 0;
}

/* /sys/class/uio/uioN/name == wanted -> N */
static int find_uio(const char *wanted)
{
	char path[300], name[64];
	struct dirent *de;
	DIR *d = opendir("/sys/class/uio");
	int n = -1;

	while (d && (de = readdir(d))) {
		if (strncmp(de->d_name, "uio", 3))
			continue;
		snprintf(path, sizeof(path), "/sys/class/uio/%s/name", de->d_name);
		if (!sysfs_read(path, name, sizeof(name)) && !strcmp(name, wanted))
			n = atoi(de->d_name + 3);
	}
	if (d)
		closedir(d);
	return n;
}

static size_t map_size(int n, int map)
{
	char path[128], v[64];

	snprintf(path, sizeof(path), "/sys/class/uio/uio%d/maps/map%d/size", n, map);
	return sysfs_read(path, v, sizeof(v)) ? 0 : strtoul(v, NULL, 0);
}

int main(void)
{
	struct sdkuio_regs *regs;
	unsigned char *buf;
	size_t sz0, sz1;
	uint32_t count, enable = 1, last = 0;
	struct pollfd pfd;
	char dev[32];
	int n, fd, i, fails = 0;
	long pg = sysconf(_SC_PAGESIZE);

	setvbuf(stdout, NULL, _IOLBF, 0);
	n = find_uio("sdkuio");
	if (n < 0) {
		fprintf(stderr, "no sdkuio device\n");
		return 1;
	}
	sz0 = map_size(n, 0);
	sz1 = map_size(n, 1);
	snprintf(dev, sizeof(dev), "/dev/uio%d", n);
	printf("%s: map0 %zu bytes, map1 %zu bytes\n", dev, sz0, sz1);
	fd = open(dev, O_RDWR);
	if (fd < 0) {
		perror(dev);
		return 1;
	}
	/* Region i is selected by the mmap offset i * page size. */
	regs = mmap(NULL, sz0, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0 * pg);
	buf = mmap(NULL, sz1, PROT_READ, MAP_SHARED, fd, 1 * pg);
	if (regs == MAP_FAILED || buf == MAP_FAILED) {
		perror("mmap");
		return 1;
	}
	for (i = 0; i < 5; i++) {
		/* Unmask, then sleep in poll()+read() until the next event. */
		if (write(fd, &enable, sizeof(enable)) != sizeof(enable))
			perror("write");
		pfd.fd = fd;
		pfd.events = POLLIN;
		if (poll(&pfd, 1, 1000) != 1 || read(fd, &count, 4) != 4) {
			printf("no interrupt\n");
			fails++;
			continue;
		}
		printf("event %u: seq=%u irq_enabled=%u buf[0]=%u buf[65535]=%u\n",
		       count, regs->seq, regs->irq_enabled, buf[0], buf[sz1 - 1]);
		if ((last && count != last + 1) || buf[0] != (regs->seq & 0xff))
			fails++;
		last = count;
	}
	/* Masked: no event may arrive. */
	pfd.fd = fd;
	pfd.events = POLLIN;
	printf("masked: poll() returns %d after 200 ms\n", poll(&pfd, 1, 200));
	munmap(regs, sz0);
	munmap(buf, sz1);
	close(fd);
	printf("%s\n", fails ? "FAIL" : "PASS");
	return fails ? 1 : 0;
}
