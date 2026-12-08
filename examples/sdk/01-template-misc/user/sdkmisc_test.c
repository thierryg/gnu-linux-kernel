// SPDX-License-Identifier: BSD-3-Clause
/*
 * sdkmisc_test.c - exercise /dev/sdkmisc: write/read, ioctl, O_NONBLOCK,
 * poll(), a reader blocked in read() woken by a writer, FIFO full.
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include "sdkmisc.h"

static int fails;
#define CHECK(c) do {						\
	if (!(c)) {							\
		printf("FAILED: %s (line %d)\n", #c, __LINE__);	\
		fails++;						\
	}								\
} while (0)

static void stats(int fd)
{
	struct sdkmisc_stats st;

	CHECK(ioctl(fd, SDKMISC_IOC_GET_STATS, &st) == 0);
	printf("stats: size=%u used=%u in=%llu out=%llu openers=%u\n", st.size, st.used,
	       (unsigned long long)st.bytes_in, (unsigned long long)st.bytes_out, st.openers);
}

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "/dev/sdkmisc";
	char buf[8192];
	struct pollfd pfd;
	int fd, fd2, status;
	__u32 one = 1, zero = 0;
	ssize_t n;
	pid_t pid;

	setvbuf(stdout, NULL, _IOLBF, 0);
	fd = open(path, O_RDWR);
	if (fd < 0) {
		perror(path);
		return 1;
	}
	CHECK(write(fd, "hello, misc device\n", 19) == 19);
	stats(fd);
	n = read(fd, buf, sizeof(buf));
	printf("read %zd bytes: %.*s", n, (int)n, buf);
	CHECK(n == 19);

	/* ioctl: a mode switch, and an unknown command (-ENOTTY). */
	CHECK(ioctl(fd, SDKMISC_IOC_SET_UPPER, &one) == 0);
	CHECK(write(fd, "upper case\n", 11) == 11);
	n = read(fd, buf, sizeof(buf));
	printf("read %zd bytes: %.*s", n, (int)n, buf);
	CHECK(n == 11 && !memcmp(buf, "UPPER CASE", 10));
	CHECK(ioctl(fd, SDKMISC_IOC_SET_UPPER, &zero) == 0);
	errno = 0;
	CHECK(ioctl(fd, _IO(SDKMISC_IOC_MAGIC, 99)) == -1 && errno == ENOTTY);
	printf("unknown ioctl: %s\n", strerror(errno));

	/* Non-blocking read on an empty FIFO. */
	fd2 = open(path, O_RDWR | O_NONBLOCK);
	CHECK(fd2 >= 0);
	errno = 0;
	CHECK(read(fd2, buf, 10) == -1 && errno == EAGAIN);
	printf("non-blocking read on empty FIFO: %s\n", strerror(errno));
	stats(fd2);

	/* poll(): writable, not readable; then readable after a write. */
	pfd.fd = fd2;
	pfd.events = POLLIN | POLLOUT;
	CHECK(poll(&pfd, 1, 0) == 1);
	printf("poll empty: revents=%s%s\n", pfd.revents & POLLIN ? "IN " : "",
	       pfd.revents & POLLOUT ? "OUT" : "");
	CHECK(write(fd2, "x", 1) == 1);
	CHECK(poll(&pfd, 1, 0) == 1 && (pfd.revents & POLLIN));
	printf("poll with data: revents=%s%s\n", pfd.revents & POLLIN ? "IN " : "",
	       pfd.revents & POLLOUT ? "OUT" : "");
	CHECK(read(fd2, buf, 1) == 1);

	/* Fill the FIFO: a non-blocking write is partial, then -EAGAIN. */
	memset(buf, 'z', sizeof(buf));
	n = write(fd2, buf, sizeof(buf));
	printf("non-blocking write of %zu bytes: %zd accepted\n", sizeof(buf), n);
	errno = 0;
	CHECK(write(fd2, buf, 1) == -1 && errno == EAGAIN);
	stats(fd2);
	CHECK(ioctl(fd2, SDKMISC_IOC_RESET) == 0);

	/* A child blocks in read(); the parent writes 200 ms later. */
	pid = fork();
	if (pid == 0) {
		n = read(fd, buf, sizeof(buf));
		printf("child: blocking read returned %zd bytes: %.*s", n, (int)n, buf);
		_exit(n == 6 ? 0 : 1);
	}
	usleep(200000);
	CHECK(write(fd2, "wake!\n", 6) == 6);
	waitpid(pid, &status, 0);
	CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
	stats(fd);
	close(fd2);
	close(fd);
	printf("%s\n", fails ? "FAIL" : "PASS");
	return fails ? 1 : 0;
}
