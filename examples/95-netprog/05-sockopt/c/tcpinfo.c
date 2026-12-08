// SPDX-License-Identifier: BSD-3-Clause
/*
 * tcpinfo.c - socket options and TCP introspection from C.
 *   tcpinfo HOST PORT BYTES [CC]
 * Connects to HOST:PORT (a sink), sets the usual options and prints what
 * the kernel really applied (SO_SNDBUF is doubled), optionally switches the
 * congestion control to CC (TCP_CONGESTION), sends BYTES, then prints
 * the TCP_INFO counters the kernel keeps for this connection.
 */
#define _GNU_SOURCE
#include <linux/tcp.h>	/* full struct tcp_info; glibc's stops at tcpi_total_retrans */
#include <time.h>
#include "../../common/netutil.h"

static int geti(int fd, int level, int name)
{
	int v = -1;
	socklen_t len = sizeof(v);

	getsockopt(fd, level, name, &v, &len);
	return v;
}

int main(int argc, char **argv)
{
	struct sockaddr_in a = { .sin_family = AF_INET };
	int one = 1, idle = 60, intvl = 10, cnt = 5, sndbuf = 65536, fd;
	long total, left;
	char cc[16] = "", *buf;
	struct tcp_info ti;
	socklen_t len = sizeof(ti);
	struct timespec t0, t1;

	if (argc < 4) {
		fprintf(stderr, "usage: tcpinfo HOST PORT BYTES [CC]\n");
		return 2;
	}
	a.sin_port = htons((uint16_t)atoi(argv[2]));
	inet_pton(AF_INET, argv[1], &a.sin_addr);
	total = left = atol(argv[3]);
	fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		die("socket");
	setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
	setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof(one));
	setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
	setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &intvl, sizeof(intvl));
	setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &cnt, sizeof(cnt));
	/* before connect(): the buffer sizes the window scale sent in the SYN */
	setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sndbuf, sizeof(sndbuf));
	if (argc > 4 && setsockopt(fd, IPPROTO_TCP, TCP_CONGESTION, argv[4],
				   (socklen_t)strlen(argv[4])))
		die("TCP_CONGESTION");
	if (connect(fd, (struct sockaddr *)&a, sizeof(a)))
		die("connect");
	len = sizeof(cc);
	getsockopt(fd, IPPROTO_TCP, TCP_CONGESTION, cc, &len);
	printf("c: nodelay=%d keepalive=%d idle=%d intvl=%d cnt=%d\n",
	       geti(fd, IPPROTO_TCP, TCP_NODELAY), geti(fd, SOL_SOCKET, SO_KEEPALIVE),
	       geti(fd, IPPROTO_TCP, TCP_KEEPIDLE), geti(fd, IPPROTO_TCP, TCP_KEEPINTVL),
	       geti(fd, IPPROTO_TCP, TCP_KEEPCNT));
	printf("c: SO_SNDBUF set %d, got %d (doubled); SO_RCVBUF %d; congestion %s\n",
	       sndbuf, geti(fd, SOL_SOCKET, SO_SNDBUF), geti(fd, SOL_SOCKET, SO_RCVBUF),
	       cc);

	buf = calloc(1, 65536);
	clock_gettime(CLOCK_MONOTONIC, &t0);
	while (left > 0) {
		size_t n = left > 65536 ? 65536 : (size_t)left;

		if (write_all(fd, buf, n))
			die("send");
		left -= (long)n;
	}
	clock_gettime(CLOCK_MONOTONIC, &t1);

	len = sizeof(ti);
	if (getsockopt(fd, IPPROTO_TCP, TCP_INFO, &ti, &len))
		die("TCP_INFO");
	printf("c: sent %ld bytes in %.0f ms; TCP_INFO (%u bytes):\n", total,
	       (double)(t1.tv_sec - t0.tv_sec) * 1e3 +
	       (double)(t1.tv_nsec - t0.tv_nsec) / 1e6,
	       len);
	printf("c:   rtt=%u us rttvar=%u us min_rtt=%u us snd_mss=%u pmtu=%u\n",
	       ti.tcpi_rtt, ti.tcpi_rttvar, ti.tcpi_min_rtt, ti.tcpi_snd_mss,
	       ti.tcpi_pmtu);
	printf("c:   snd_cwnd=%u ssthresh=%u total_retrans=%u lost=%u unacked=%u\n",
	       ti.tcpi_snd_cwnd, ti.tcpi_snd_ssthresh, ti.tcpi_total_retrans,
	       ti.tcpi_lost, ti.tcpi_unacked);
	printf("c:   delivery_rate=%.1f Mbit/s bytes_acked=%llu wscale=%u/%u\n",
	       (double)ti.tcpi_delivery_rate * 8 / 1e6,
	       (unsigned long long)ti.tcpi_bytes_acked,
	       ti.tcpi_snd_wscale, ti.tcpi_rcv_wscale);
	close(fd);
	free(buf);
	return 0;
}
