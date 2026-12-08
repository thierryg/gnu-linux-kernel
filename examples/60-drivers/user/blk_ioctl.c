// SPDX-License-Identifier: BSD-3-Clause
/*
 * blk_ioctl.c - what a block device answers to the classic block ioctls
 * (served by block/ioctl.c, or by the driver: HDIO_GETGEO -> .getgeo).
 */
#include <fcntl.h>
#include <linux/fs.h>
#include <linux/hdreg.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "/dev/kramdisk0";
	struct hd_geometry geo;
	uint64_t bytes;
	unsigned long sectors;
	int ssz, pbsz, ro, ra, fd = open(path, O_RDONLY);

	if (fd < 0) {
		perror(path);
		return 1;
	}
	if (!ioctl(fd, BLKGETSIZE64, &bytes))
		printf("BLKGETSIZE64  %llu bytes\n", (unsigned long long)bytes);
	if (!ioctl(fd, BLKGETSIZE, &sectors))
		printf("BLKGETSIZE    %lu sectors of 512 bytes\n", sectors);
	if (!ioctl(fd, BLKSSZGET, &ssz))
		printf("BLKSSZGET     %d (logical block size)\n", ssz);
	if (!ioctl(fd, BLKPBSZGET, &pbsz))
		printf("BLKPBSZGET    %d (physical block size)\n", pbsz);
	if (!ioctl(fd, BLKROGET, &ro))
		printf("BLKROGET      %d\n", ro);
	if (!ioctl(fd, BLKRAGET, &ra))
		printf("BLKRAGET      %d sectors of read-ahead\n", ra);
	if (!ioctl(fd, HDIO_GETGEO, &geo))
		printf("HDIO_GETGEO   C/H/S %u/%u/%u start %lu\n", geo.cylinders,
		       geo.heads, geo.sectors, geo.start);
	close(fd);
	return 0;
}
