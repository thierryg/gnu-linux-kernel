// SPDX-License-Identifier: BSD-3-Clause
/*
 * wq_test.c - exercise /dev/waitq and /dev/waitq_manual (waitq.ko).
 * Shows a reader sleeping (state S, wchan), the wake-up by write(),
 * -ERESTARTSYS seen as EINTR or as a transparent restart (SA_RESTART),
 * poll() and O_NONBLOCK.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static double now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

static void msleep(int ms)
{
	struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };

	nanosleep(&ts, NULL);
}

/* Print the scheduler state (3rd field of /proc/PID/stat) and wchan. */
static void show_task(pid_t pid)
{
	char path[64], line[512], wchan[128] = "?";
	char *p, state = '?';
	FILE *f;

	snprintf(path, sizeof(path), "/proc/%d/stat", pid);
	f = fopen(path, "r");
	if (f && fgets(line, sizeof(line), f)) {
		p = strrchr(line, ')');
		if (p)
			state = p[2];
	}
	if (f)
		fclose(f);
	snprintf(path, sizeof(path), "/proc/%d/wchan", pid);
	f = fopen(path, "r");
	if (f) {
		if (!fgets(wchan, sizeof(wchan), f))
			strcpy(wchan, "?");
		fclose(f);
	}
	printf("  parent: reader %d is in state '%c', wchan=%s\n", pid, state,
	       wchan);
}

static void on_sig(int sig)
{
	(void)sig;
}

/* Child: one blocking read, report the result and the time slept. */
static void reader(const char *dev, int restart)
{
	struct sigaction sa;
	char buf[64];
	double t0;
	ssize_t n;
	int fd;

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_sig;
	sa.sa_flags = restart ? SA_RESTART : 0;
	sigaction(SIGUSR1, &sa, NULL);

	fd = open(dev, O_RDONLY);
	if (fd < 0) {
		perror(dev);
		exit(1);
	}
	t0 = now_ms();
	n = read(fd, buf, sizeof(buf) - 1);
	if (n < 0) {
		printf("  child : read() = -1, errno=%s after %.0f ms\n",
		       strerrorname_np(errno), now_ms() - t0);
	} else {
		buf[n] = 0;
		printf("  child : read() = %zd \"%s\" after %.0f ms\n", n, buf,
		       now_ms() - t0);
	}
	fflush(stdout);
	exit(0);
}

static void put(const char *dev, const char *msg)
{
	int fd = open(dev, O_WRONLY);

	if (fd < 0 || write(fd, msg, strlen(msg)) < 0)
		perror("write");
	if (fd >= 0)
		close(fd);
}

static void blocking_test(const char *dev)
{
	pid_t pid;

	printf("[%s] blocking read, writer after 300 ms\n", dev);
	fflush(stdout);
	pid = fork();
	if (!pid)
		reader(dev, 0);
	msleep(300);
	show_task(pid);
	printf("  parent: write(\"hello\")\n");
	fflush(stdout);
	put(dev, "hello");
	waitpid(pid, NULL, 0);
}

static void signal_test(const char *dev, int restart)
{
	pid_t pid;

	printf("[%s] SIGUSR1 after 200 ms, handler %s SA_RESTART\n", dev,
	       restart ? "with" : "without");
	fflush(stdout);
	pid = fork();
	if (!pid)
		reader(dev, restart);
	msleep(200);
	kill(pid, SIGUSR1);
	msleep(100);
	if (restart) {
		show_task(pid);
		printf("  parent: write(\"again\")\n");
		fflush(stdout);
		put(dev, "again");
	}
	waitpid(pid, NULL, 0);
}

static void poll_test(const char *dev)
{
	struct pollfd pfd;
	double t0;
	pid_t pid;
	int r;

	printf("[%s] poll()\n", dev);
	pfd.fd = open(dev, O_RDONLY | O_NONBLOCK);
	pfd.events = POLLIN;
	t0 = now_ms();
	r = poll(&pfd, 1, 100);
	printf("  poll(timeout=100) = %d after %.0f ms (no data)\n", r,
	       now_ms() - t0);
	{
		char c;
		ssize_t n = read(pfd.fd, &c, 1);

		printf("  O_NONBLOCK read() = %zd, errno=%s\n", n,
		       n < 0 ? strerrorname_np(errno) : "0");
	}
	fflush(stdout);
	pid = fork();
	if (!pid) {
		msleep(150);
		put(dev, "polled");
		exit(0);
	}
	t0 = now_ms();
	r = poll(&pfd, 1, 2000);
	printf("  poll(timeout=2000) = %d revents=%s%s after %.0f ms\n", r,
	       pfd.revents & POLLIN ? "POLLIN" : "",
	       pfd.revents & POLLRDNORM ? "|POLLRDNORM" : "", now_ms() - t0);
	{
		char buf[32];
		ssize_t n = read(pfd.fd, buf, sizeof(buf) - 1);

		buf[n > 0 ? n : 0] = 0;
		printf("  read() = %zd \"%s\"\n", n, buf);
	}
	waitpid(pid, NULL, 0);
	close(pfd.fd);
}

int main(void)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	blocking_test("/dev/waitq");
	blocking_test("/dev/waitq_manual");
	signal_test("/dev/waitq", 0);
	signal_test("/dev/waitq_manual", 1);
	poll_test("/dev/waitq");
	return 0;
}
