// SPDX-License-Identifier: BSD-3-Clause
/*
 * ring_test.c - exercises /dev/ring0: blocking read woken by a writer,
 * O_NONBLOCK (EAGAIN), poll() readiness, SIGIO through fasync, lseek on a
 * stream (ESPIPE), and the ioctl interface.
 *
 *   ring_test [/dev/ring0]
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include "../ring/ring_ioctl.h"

static const char *path = "/dev/ring0";
static volatile sig_atomic_t sigio_count;

static double now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

static void die(const char *what)
{
	perror(what);
	exit(1);
}

static void *reader(void *arg)
{
	int fd = *(int *)arg;
	char buf[64] = "";
	double t0 = now_ms();
	ssize_t n = read(fd, buf, sizeof(buf) - 1);	/* sleeps in the driver */

	printf("reader: read() returned %zd \"%s\" after %.0f ms\n",
	       n, n > 0 ? buf : "", now_ms() - t0);
	return NULL;
}

static void on_sigio(int sig)
{
	(void)sig;
	sigio_count++;
}

int main(int argc, char **argv)
{
	struct ring_stats st;
	struct pollfd pfd;
	pthread_t th;
	__u32 size, count;
	char buf[8192];
	ssize_t n, total;
	int fd, fd2, flags;

	if (argc > 1)
		path = argv[1];
	fd = open(path, O_RDWR);
	if (fd < 0)
		die(path);
	if (ioctl(fd, RING_IOCRESET) || ioctl(fd, RING_IOCGSIZE, &size))
		die("ioctl");
	printf("1. %s: capacity %u bytes (RING_IOCGSIZE = 0x%08lx)\n", path, size,
	       (unsigned long)RING_IOCGSIZE);

	/* 2. Empty ring, non-blocking read. */
	fd2 = open(path, O_RDWR | O_NONBLOCK);
	if (fd2 < 0)
		die("open O_NONBLOCK");
	n = read(fd2, buf, sizeof(buf));
	printf("2. O_NONBLOCK read on empty ring: %zd (%s)\n", n,
	       n < 0 ? strerrorname_np(errno) : "data");

	/* 3. poll() with a timeout on the empty ring. */
	pfd.fd = fd;
	pfd.events = POLLIN | POLLOUT;
	n = poll(&pfd, 1, 100);
	printf("3. poll(empty): %zd, revents=%s%s\n", n,
	       pfd.revents & POLLIN ? "POLLIN " : "",
	       pfd.revents & POLLOUT ? "POLLOUT" : "");

	/* 4. Blocking read in a thread, woken by our write 200 ms later. */
	pthread_create(&th, NULL, reader, &fd);
	usleep(200000);
	if (write(fd, "hello", 5) != 5)
		die("write");
	pthread_join(th, NULL);

	/* 5. Fill the ring with non-blocking writes until EAGAIN. */
	memset(buf, 'x', sizeof(buf));
	total = 0;
	while ((n = write(fd2, buf, sizeof(buf))) > 0)
		total += n;
	printf("5. non-blocking writes stored %zd bytes, then %s\n", total,
	       strerrorname_np(errno));
	ioctl(fd, RING_IOCGCOUNT, &count);
	n = poll(&pfd, 1, 0);
	printf("   RING_IOCGCOUNT=%u, poll(full): revents=%s%s\n", count,
	       pfd.revents & POLLIN ? "POLLIN " : "",
	       pfd.revents & POLLOUT ? "POLLOUT" : "(no POLLOUT)");
	ioctl(fd, RING_IOCRESET);

	/* 6. SIGIO: ask for a signal when data arrives (fasync). */
	signal(SIGIO, on_sigio);
	fcntl(fd, F_SETOWN, getpid());
	flags = fcntl(fd, F_GETFL);
	fcntl(fd, F_SETFL, flags | O_ASYNC);
	if (write(fd2, "ping", 4) != 4)
		die("write ping");
	usleep(10000);
	printf("6. SIGIO received %d time(s) after a write by another fd\n",
	       (int)sigio_count);
	fcntl(fd, F_SETFL, flags);
	read(fd, buf, sizeof(buf));

	/* 7. A FIFO has no file position. */
	if (lseek(fd, 0, SEEK_SET) < 0)
		printf("7. lseek: %s (stream_open)\n", strerrorname_np(errno));

	/* 8. Errors of the ioctl interface. */
	if (ioctl(fd, _IO('r', 42)) < 0)
		printf("8. unknown ioctl: %s\n", strerrorname_np(errno));
	size = 8;
	if (ioctl(fd, RING_IOCSSIZE, &size) < 0)
		printf("   RING_IOCSSIZE 8: %s\n", strerrorname_np(errno));
	if (ioctl(fd, RING_IOCGSTATS, (void *)16) < 0)
		printf("   RING_IOCGSTATS with a bad pointer: %s\n",
		       strerrorname_np(errno));

	if (ioctl(fd, RING_IOCGSTATS, &st))
		die("RING_IOCGSTATS");
	printf("9. stats: in=%llu out=%llu read_waits=%u write_waits=%u\n",
	       (unsigned long long)st.bytes_in, (unsigned long long)st.bytes_out,
	       st.read_waits, st.write_waits);
	close(fd2);
	close(fd);
	return 0;
}
