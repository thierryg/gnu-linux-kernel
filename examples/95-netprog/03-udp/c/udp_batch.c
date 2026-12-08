// SPDX-License-Identifier: BSD-3-Clause
/*
 * udp_batch.c - three ways to send many UDP datagrams, and two to receive them.
 *   udp_batch send HOST PORT COUNT single|mmsg|gso
 *       single: one sendto() per 1400-byte datagram
 *       mmsg:   sendmmsg(), 64 datagrams per system call (Linux 3.0)
 *       gso:    UDP_SEGMENT, one 61,600-byte send() cut into 44 datagrams
 *               of 1400 bytes by the stack, as late as possible (4.18)
 *   udp_batch recv PORT [gro]
 *       recvmmsg() 64 at a time (2.6.33); with "gro", UDP_GRO (5.0) lets the
 *       kernel hand us coalesced super-datagrams plus a UDP_GRO cmsg giving
 *       the segment size. Waits up to 10 s for the first datagram, then stops
 *       after 1 s of silence and prints counters.
 */
#define _GNU_SOURCE
#include <netinet/udp.h>	/* UDP_SEGMENT, UDP_GRO, SOL_UDP */
#include <sys/time.h>
#include <time.h>
#include "../../common/netutil.h"

#define DGRAM 1400
#define BATCH 64
#define GSO_SEGS 44

static double now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static int do_send(const char *host, const char *port, long count, const char *mode)
{
	static char buf[DGRAM * GSO_SEGS];
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(atoi(port)) };
	long sent = 0, calls = 0;
	double t0;
	int fd = socket(AF_INET, SOCK_DGRAM, 0);

	if (fd < 0 || inet_pton(AF_INET, host, &a.sin_addr) != 1)
		die("socket/address");
	if (connect(fd, (struct sockaddr *)&a, sizeof(a)))
		die("connect");
	memset(buf, 'x', sizeof(buf));
	t0 = now();
	if (!strcmp(mode, "single")) {
		for (; sent < count; sent++, calls++)
			if (send(fd, buf, DGRAM, 0) < 0)
				die("send");
	} else if (!strcmp(mode, "mmsg")) {
		struct mmsghdr m[BATCH];
		struct iovec iov[BATCH];

		memset(m, 0, sizeof(m));
		for (int i = 0; i < BATCH; i++) {
			iov[i] = (struct iovec){ buf, DGRAM };
			m[i].msg_hdr.msg_iov = &iov[i];
			m[i].msg_hdr.msg_iovlen = 1;
		}
		while (sent < count) {
			int n = count - sent < BATCH ? (int)(count - sent) : BATCH;

			n = sendmmsg(fd, m, (unsigned int)n, 0);
			if (n < 0)
				die("sendmmsg");
			sent += n;
			calls++;
		}
	} else if (!strcmp(mode, "gso")) {
		int seg = DGRAM;

		if (setsockopt(fd, SOL_UDP, UDP_SEGMENT, &seg, sizeof(seg)))
			die("UDP_SEGMENT");
		while (sent < count) {
			long n = count - sent < GSO_SEGS ? count - sent : GSO_SEGS;

			if (send(fd, buf, (size_t)n * DGRAM, 0) < 0)
				die("send (gso)");
			sent += n;
			calls++;
		}
	} else {
		fprintf(stderr, "unknown mode %s\n", mode);
		return 2;
	}
	printf("send %-6s: %ld datagrams in %ld system calls, %.1f ms\n",
	       mode, sent, calls, (now() - t0) * 1e3);
	return 0;
}

static int do_recv(const char *port, int gro)
{
	static char bufs[BATCH][65536];
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(atoi(port)) };
	struct mmsghdr m[BATCH];
	struct iovec iov[BATCH];
	char ctl[BATCH][CMSG_SPACE(sizeof(int))];
	struct timeval tv = { .tv_sec = 10 };	/* for the first datagram */
	long dgrams = 0, segs = 0, bytes = 0, calls = 0, coalesced = 0;
	int one = 1, rcvbuf = 8 << 20, fd = socket(AF_INET, SOCK_DGRAM, 0);
	double t0 = 0;

	if (fd < 0)
		die("socket");
	/* SO_RCVBUFFORCE (root) ignores net.core.rmem_max */
	setsockopt(fd, SOL_SOCKET, SO_RCVBUFFORCE, &rcvbuf, sizeof(rcvbuf));
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	if (gro && setsockopt(fd, SOL_UDP, UDP_GRO, &one, sizeof(one)))
		die("UDP_GRO");
	if (bind(fd, (struct sockaddr *)&a, sizeof(a)))
		die("bind");
	printf("recv: port %s, UDP_GRO %s\n", port, gro ? "on" : "off");
	fflush(stdout);
	for (;;) {
		int n;

		for (int i = 0; i < BATCH; i++) {
			iov[i] = (struct iovec){ bufs[i], sizeof(bufs[i]) };
			m[i].msg_hdr = (struct msghdr){
				.msg_iov = &iov[i], .msg_iovlen = 1,
				.msg_control = ctl[i], .msg_controllen = sizeof(ctl[i]) };
		}
		/* MSG_WAITFORONE: block for the first one, then take what is queued */
		n = recvmmsg(fd, m, BATCH, MSG_WAITFORONE, NULL);
		if (n < 0)
			break;	/* EAGAIN: 1 s of silence */
		if (!calls++) {
			t0 = now();
			tv.tv_sec = 1;	/* from now on, 1 s of silence ends the test */
			setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
		}
		for (int i = 0; i < n; i++) {
			struct cmsghdr *c = CMSG_FIRSTHDR(&m[i].msg_hdr);
			int gso = 0;

			if (c && c->cmsg_level == SOL_UDP && c->cmsg_type == UDP_GRO)
				memcpy(&gso, CMSG_DATA(c), sizeof(gso));
			dgrams++;
			bytes += m[i].msg_len;
			if (gso && m[i].msg_len > (unsigned int)gso) {
				coalesced++;
				segs += (m[i].msg_len + gso - 1) / gso;
			} else {
				segs++;
			}
		}
	}
	printf("recv: %ld wire datagrams (%ld bytes) as %ld reads (%ld coalesced) "
	       "in %ld recvmmsg calls, %.1f ms\n", segs, bytes, dgrams, coalesced,
	       calls, calls ? (now() - t0 - 1.0) * 1e3 : 0.0);
	return 0;
}

int main(int argc, char **argv)
{
	if (argc == 6 && !strcmp(argv[1], "send"))
		return do_send(argv[2], argv[3], atol(argv[4]), argv[5]);
	if ((argc == 3 || argc == 4) && !strcmp(argv[1], "recv"))
		return do_recv(argv[2], argc == 4);
	fprintf(stderr, "usage: udp_batch send HOST PORT COUNT single|mmsg|gso\n"
		"       udp_batch recv PORT [gro]\n");
	return 2;
}
