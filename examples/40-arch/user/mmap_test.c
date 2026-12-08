// SPDX-License-Identifier: BSD-3-Clause
/*
 * mmap_test.c - map the three mmapdrv.ko devices and use the mappings.
 * For each device: mmap() 4 shared pages, read the kernel's strings,
 * store through the mapping, read() the device to see the store from the
 * kernel side, print the VMA from /proc/self/maps and its VmFlags from
 * /proc/self/smaps, then try an oversized mapping (must fail).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

/* Print the maps line and the VmFlags of the VMA that contains addr. */
static void show_vma(void *addr)
{
	unsigned long start, end, a = (unsigned long)addr;
	char line[512];
	int found = 0;
	FILE *f = fopen("/proc/self/smaps", "r");

	while (f && fgets(line, sizeof(line), f)) {
		if (sscanf(line, "%lx-%lx ", &start, &end) == 2) {
			if (found)
				break;
			if (a >= start && a < end) {
				found = 1;
				printf("  maps   : %s", line);
			}
		} else if (found && (!strncmp(line, "Rss:", 4) ||
				     !strncmp(line, "VmFlags:", 8))) {
			printf("  smaps  : %s", line);
		}
	}
	if (f)
		fclose(f);
}

static void test(const char *dev)
{
	long pg = sysconf(_SC_PAGESIZE);
	char kbuf[128];
	char *map;
	int fd, i;

	printf("== %s ==\n", dev);
	fd = open(dev, O_RDWR);
	if (fd < 0) {
		perror(dev);
		return;
	}
	map = mmap(NULL, 4 * pg, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (map == MAP_FAILED) {
		perror("mmap");
		close(fd);
		return;
	}
	printf("  mmap() = %p (4 pages)\n", (void *)map);
	show_vma(map);			/* before any access: Rss shows faults */
	for (i = 0; i < 4; i++)
		printf("  page %d: \"%s\"\n", i, map + i * pg);
	strcpy(map + pg + 64, "user space wrote this through the mapping");
	if (pread(fd, kbuf, sizeof(kbuf), pg + 64) > 0)
		printf("  read() at offset %ld: \"%s\"\n", pg + 64, kbuf);
	show_vma(map);
	munmap(map, 4 * pg);

	map = mmap(NULL, 5 * pg, PROT_READ, MAP_SHARED, fd, 0);
	printf("  mmap(5 pages) = %s\n",
	       map == MAP_FAILED ? strerrorname_np(errno) : "success?!");
	if (map != MAP_FAILED)
		munmap(map, 5 * pg);
	close(fd);
}

int main(void)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	test("/dev/mmap_remap");
	test("/dev/mmap_fault");
	test("/dev/mmap_prepare");
	return 0;
}
