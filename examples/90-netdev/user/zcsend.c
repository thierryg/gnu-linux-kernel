// SPDX-License-Identifier: BSD-3-Clause
/*
 * zcsend.c - TCP bulk send with plain send() or with MSG_ZEROCOPY, and a
 *            sink. Reports throughput, the sender's CPU time and how the
 *            kernel completed the zero-copy sends.
 *
 *   zcsend -s [-p PORT]                         sink (reads and discards)
 *   zcsend -c ADDR [-p PORT] [-m MB] [-z]       sender (-z: MSG_ZEROCOPY)
 *
 * With MSG_ZEROCOPY the pages of the user buffer are pinned and attached
 * to the skbs as fragments; completions come back on the socket error
 * queue (SO_EE_ORIGIN_ZEROCOPY). If the kernel had to copy anyway (for
 * instance because the skb loops back to a local socket), the completion
 * carries SO_EE_CODE_ZEROCOPY_COPIED.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <linux/errqueue.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#ifndef SO_ZEROCOPY
#define SO_ZEROCOPY 60
#endif
#ifndef MSG_ZEROCOPY
#define MSG_ZEROCOPY 0x4000000
#endif

#define CHUNK (64 * 1024)

static long completions, copied;

static void read_errqueue(int fd, int block)
{
	for (;;) {
		char ctrl[128];
		struct msghdr msg = { .msg_control = ctrl,
				      .msg_controllen = sizeof(ctrl) };
		struct cmsghdr *cm;

		if (block) {
			struct pollfd p = { .fd = fd, .events = 0 };

			poll(&p, 1, 100);	/* POLLERR is always reported */
		}
		if (recvmsg(fd, &msg, MSG_ERRQUEUE | MSG_DONTWAIT) < 0)
			return;
		for (cm = CMSG_FIRSTHDR(&msg); cm; cm = CMSG_NXTHDR(&msg, cm)) {
			struct sock_extended_err *e = (void *)CMSG_DATA(cm);

			if (e->ee_origin != SO_EE_ORIGIN_ZEROCOPY)
				continue;
			/* ee_info..ee_data: range of completed send calls */
			completions += e->ee_data - e->ee_info + 1;
			if (e->ee_code & SO_EE_CODE_ZEROCOPY_COPIED)
				copied += e->ee_data - e->ee_info + 1;
		}
	}
}

static double cpu_s(void)
{
	struct rusage ru;

	getrusage(RUSAGE_SELF, &ru);
	return ru.ru_utime.tv_sec + ru.ru_stime.tv_sec +
	       (ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) / 1e6;
}

int main(int argc, char **argv)
{
	struct sockaddr_in sa = { .sin_family = AF_INET };
	int server = 0, zc = 0, mb = 1024, port = 7100, opt, fd;
	const char *addr = NULL;
	static char buf[CHUNK];
	long long sent = 0, total;
	struct timespec t0, t1;
	long calls = 0;

	while ((opt = getopt(argc, argv, "sc:p:m:z")) != -1) {
		switch (opt) {
		case 's': server = 1; break;
		case 'c': addr = optarg; break;
		case 'p': port = atoi(optarg); break;
		case 'm': mb = atoi(optarg); break;
		case 'z': zc = 1; break;
		default: return 2;
		}
	}
	sa.sin_port = htons(port);
	fd = socket(AF_INET, SOCK_STREAM, 0);
	if (server) {
		int one = 1, c;

		setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
		if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) || listen(fd, 1))
			return 1;
		c = accept(fd, NULL, NULL);
		while (read(c, buf, sizeof(buf)) > 0)
			;
		return 0;
	}
	if (!addr)
		return 2;
	if (zc) {
		int one = 1;

		if (setsockopt(fd, SOL_SOCKET, SO_ZEROCOPY, &one, sizeof(one))) {
			perror("SO_ZEROCOPY");
			return 1;
		}
	}
	inet_pton(AF_INET, addr, &sa.sin_addr);
	if (connect(fd, (struct sockaddr *)&sa, sizeof(sa))) {
		perror("connect");
		return 1;
	}
	memset(buf, 'z', sizeof(buf));
	total = (long long)mb << 20;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	double c0 = cpu_s();

	while (sent < total) {
		ssize_t r = send(fd, buf, CHUNK, zc ? MSG_ZEROCOPY : 0);

		if (r < 0) {
			if (errno == ENOBUFS) {	/* optmem full: reap completions */
				read_errqueue(fd, 1);
				continue;
			}
			perror("send");
			return 1;
		}
		sent += r;
		calls++;
		if (zc)
			read_errqueue(fd, 0);
	}
	while (zc && completions < calls)
		read_errqueue(fd, 1);
	clock_gettime(CLOCK_MONOTONIC, &t1);
	double el = t1.tv_sec - t0.tv_sec + (t1.tv_nsec - t0.tv_nsec) / 1e9;

	printf("%-12s %5d MiB in %.2f s = %6.2f Gbit/s, sender CPU %.2f s",
	       zc ? "MSG_ZEROCOPY" : "send()", mb, el, sent * 8 / el / 1e9,
	       cpu_s() - c0);
	if (zc)
		printf(", completions %ld (copied %ld)", completions, copied);
	printf("\n");
	close(fd);
	return 0;
}
