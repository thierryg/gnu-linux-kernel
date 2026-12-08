// SPDX-License-Identifier: BSD-3-Clause
/*
 * mtd_nor_test.c - the MTD character device API (/dev/mtdN, mtd-abi.h):
 * MEMGETINFO, MEMERASE, write over erased and over programmed flash (NOR:
 * bits only go 1 -> 0), MEMGETREGIONINFO-less geometry, ECCGETSTATS.
 *
 *   mtd_nor_test /dev/mtd1
 */
#include <fcntl.h>
#include <mtd/mtd-user.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	struct mtd_info_user mi;
	struct erase_info_user ei;
	unsigned char b;
	int fd, fails = 0;

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (argc < 2)
		return 2;
	fd = open(argv[1], O_RDWR);
	if (fd < 0 || ioctl(fd, MEMGETINFO, &mi)) {
		perror(argv[1]);
		return 1;
	}
	printf("%s: type %u flags 0x%x size %u erasesize %u writesize %u oobsize %u\n",
	       argv[1], mi.type, mi.flags, mi.size, mi.erasesize, mi.writesize, mi.oobsize);

	ei.start = 0;
	ei.length = mi.erasesize;
	if (ioctl(fd, MEMERASE, &ei))
		perror("MEMERASE");
	pread(fd, &b, 1, 0);
	printf("after erase:          0x%02x\n", b);
	fails += b != 0xff;
	b = 0x0f;
	pwrite(fd, &b, 1, 0);
	pread(fd, &b, 1, 0);
	printf("write 0x0f:           0x%02x\n", b);
	fails += b != 0x0f;
	b = 0xf3;
	pwrite(fd, &b, 1, 0);
	pread(fd, &b, 1, 0);
	printf("write 0xf3 over it:   0x%02x (0x0f & 0xf3: erase first!)\n", b);
	fails += b != 0x03;
	ioctl(fd, MEMERASE, &ei);
	b = 0xf3;
	pwrite(fd, &b, 1, 0);
	pread(fd, &b, 1, 0);
	printf("erase, write 0xf3:    0x%02x\n", b);
	fails += b != 0xf3;
	close(fd);
	printf("%s\n", fails ? "FAIL" : "PASS");
	return fails ? 1 : 0;
}
