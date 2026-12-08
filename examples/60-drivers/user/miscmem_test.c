// SPDX-License-Identifier: BSD-3-Clause
/*
 * miscmem_test.c - positional I/O on /dev/miscmem: pwrite/pread, lseek with
 * SEEK_SET/SEEK_CUR/SEEK_END, reads at the end (EOF) and writes past it.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "/dev/miscmem";
	char buf[32] = "";
	ssize_t n;
	off_t off;
	int fd = open(path, O_RDWR);

	if (fd < 0) {
		perror(path);
		return 1;
	}
	n = pwrite(fd, "at-100", 6, 100);
	printf("pwrite(\"at-100\", off 100) = %zd\n", n);
	n = pread(fd, buf, 6, 100);
	printf("pread(6, off 100) = %zd \"%.6s\"\n", n, buf);
	off = lseek(fd, 0, SEEK_END);
	printf("lseek(0, SEEK_END) = %lld\n", (long long)off);
	n = read(fd, buf, sizeof(buf));
	printf("read at end = %zd (EOF)\n", n);
	n = write(fd, "x", 1);
	printf("write at end = %zd (%s)\n", n, n < 0 ? strerrorname_np(errno) : "ok");
	off = lseek(fd, -6, SEEK_CUR);
	printf("lseek(-6, SEEK_CUR) = %lld\n", (long long)off);
	off = lseek(fd, 5000, SEEK_SET);
	printf("lseek(5000, SEEK_SET) = %lld (%s)\n", (long long)off,
	       off < 0 ? strerrorname_np(errno) : "ok");
	close(fd);
	return 0;
}
