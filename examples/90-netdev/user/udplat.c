// SPDX-License-Identifier: BSD-3-Clause
/*
 * udplat.c - time the send() and recv() system calls for fixed-size
 *            messages, UDP or TCP (the 2007 "1024 bytes every second"
 *            benchmark, at one message per millisecond).
 *
 *   udplat -s [-T] [-p PORT] [-n COUNT]                       receiver
 *   udplat -c ADDR [-T] [-p PORT] [-n COUNT] [-l LEN] [-i US] sender
 *
 * The receiver waits with poll() (20 s idle timeout) and times only the
 * recv() call that follows: the system call and the copy to user space,
 * not the wait.
 */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static long long now_ns(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static int cmp(const void *a, const void *b)
{
	long long x = *(const long long *)a, y = *(const long long *)b;

	return x < y ? -1 : x > y;
}

static void report(const char *what, long long *v, int n)
{
	long long sum = 0;
	int i;

	if (!n) {
		printf("%s: no sample\n", what);
		return;
	}
	qsort(v, n, sizeof(*v), cmp);
	for (i = 0; i < n; i++)
		sum += v[i];
	printf("%s: n=%d min=%.2f avg=%.2f p50=%.2f p99=%.2f us\n", what, n,
	       v[0] / 1e3, sum / 1e3 / n, v[n / 2] / 1e3, v[n * 99 / 100] / 1e3);
}

int main(int argc, char **argv)
{
	int tcp = 0, server = 0, port = 7000, count = 1000, len = 1024, gap = 1000;
	const char *addr = NULL;
	struct sockaddr_in sa = { .sin_family = AF_INET };
	long long *t;
	char *buf;
	int opt, fd, i, n = 0;

	while ((opt = getopt(argc, argv, "sc:Tp:n:l:i:")) != -1) {
		switch (opt) {
		case 's': server = 1; break;
		case 'c': addr = optarg; break;
		case 'T': tcp = 1; break;
		case 'p': port = atoi(optarg); break;
		case 'n': count = atoi(optarg); break;
		case 'l': len = atoi(optarg); break;
		case 'i': gap = atoi(optarg); break;
		default: return 2;
		}
	}
	if (!server && !addr)
		return 2;
	t = calloc(count, sizeof(*t));
	buf = calloc(1, 65536);
	if (!t || !buf)
		return 1;
	memset(buf, 'x', 65536);
	sa.sin_port = htons(port);
	fd = socket(AF_INET, tcp ? SOCK_STREAM : SOCK_DGRAM, 0);
	if (fd < 0)
		return 1;

	if (server) {
		int one = 1, c = fd;
		struct pollfd p;

		setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
		if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
			perror("bind");
			return 1;
		}
		if (tcp) {
			listen(fd, 1);
			c = accept(fd, NULL, NULL);
		}
		p.fd = c;
		p.events = POLLIN;
		while (n < count && poll(&p, 1, 20000) > 0) {
			long long t0 = now_ns();
			ssize_t r = recv(c, buf, 65536, 0);

			if (r <= 0)
				break;
			t[n++] = now_ns() - t0;
		}
		report(tcp ? "tcp recv()" : "udp recv()", t, n);
		return 0;
	}

	inet_pton(AF_INET, addr, &sa.sin_addr);
	if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
		perror("connect");
		return 1;
	}
	if (tcp) {
		int one = 1;

		setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
	}
	for (i = 0; i < count; i++) {
		long long t0 = now_ns();

		if (send(fd, buf, len, 0) != len)
			perror("send");
		t[n++] = now_ns() - t0;
		usleep(gap);
	}
	report(tcp ? "tcp send()" : "udp send()", t, n);
	close(fd);
	return 0;
}
