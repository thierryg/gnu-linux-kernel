// SPDX-License-Identifier: BSD-3-Clause
/*
 * sdk_rust_misc_test.c - exercise /dev/sdk-rust-misc (a Rust driver) from C:
 * the ABI is the same as for a C driver.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define SET_UPPER	_IOW(0xE7, 0, uint32_t)
#define GET_STATS	_IOR(0xE7, 1, uint64_t[2])

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAILED: %s (line %d)\n", #c, __LINE__); \
			fails++; } } while (0)

int main(void)
{
	uint64_t st[2];
	uint32_t one = 1, bad = 7;
	char buf[128];
	ssize_t n;
	int fd = open("/dev/sdk-rust-misc", O_RDWR);

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (fd < 0) {
		perror("/dev/sdk-rust-misc");
		return 1;
	}
	CHECK(write(fd, "hello from C, ", 14) == 14);
	CHECK(ioctl(fd, SET_UPPER, &one) == 0);
	CHECK(write(fd, "to rust\n", 8) == 8);
	n = pread(fd, buf, sizeof(buf), 0);
	printf("read %zd bytes: %.*s", n, (int)n, buf);
	CHECK(n == 22 && !memcmp(buf, "hello from C, TO RUST\n", 22));
	n = pread(fd, buf, sizeof(buf), 6);
	printf("read at offset 6: %.*s", (int)n, buf);
	errno = 0;
	CHECK(ioctl(fd, SET_UPPER, &bad) == -1 && errno == EINVAL);
	printf("SET_UPPER 7: %s\n", strerror(errno));
	errno = 0;
	CHECK(ioctl(fd, _IO(0xE7, 9)) == -1 && errno == ENOTTY);
	printf("unknown ioctl: %s\n", strerror(errno));
	CHECK(ioctl(fd, GET_STATS, st) == 0);
	printf("stats: %llu bytes in, %llu bytes out\n",
	       (unsigned long long)st[0], (unsigned long long)st[1]);
	CHECK(st[0] == 22 && st[1] == 38);
	close(fd);
	printf("%s\n", fails ? "FAIL" : "PASS");
	return fails ? 1 : 0;
}
