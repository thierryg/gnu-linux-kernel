// SPDX-License-Identifier: BSD-3-Clause
/*
 * ping.c - ICMP echo with a raw socket or with an unprivileged ping socket.
 *   ping raw|dgram HOST COUNT
 *     raw    SOCK_RAW/IPPROTO_ICMP: needs CAP_NET_RAW; we build the whole
 *            ICMP message (checksum included) and receive the IP header too,
 *            plus every ICMP packet that reaches the host
 *     dgram  SOCK_DGRAM/IPPROTO_ICMP ("ping socket", Linux 3.0): allowed if
 *            our gid is inside net.ipv4.ping_group_range; the kernel fills
 *            the identifier (our "port") and the checksum, and only gives
 *            us the replies to our own requests, without IP header
 */
#define _GNU_SOURCE
#include <netinet/ip.h>
#include <netinet/ip_icmp.h>
#include <sys/time.h>
#include <time.h>
#include "../../common/netutil.h"

static uint16_t csum(const void *data, size_t len)	/* RFC 1071 */
{
	const uint16_t *p = data;
	uint32_t sum = 0;

	for (; len > 1; len -= 2)
		sum += *p++;
	if (len)
		sum += *(const uint8_t *)p;
	sum = (sum >> 16) + (sum & 0xffff);
	sum += sum >> 16;
	return (uint16_t)~sum;
}

/* wait for the reply to request seq; prints it, returns 0 (or -1: timeout) */
static int wait_reply(int fd, int raw, uint16_t id, int seq, const char *mode,
		      const char *host, const struct timespec *t0)
{
	char buf[1500];
	struct timespec t1;

	for (;;) {	/* a raw socket also sees our own request on lo, and more */
		ssize_t n = recv(fd, buf, sizeof(buf), 0);
		struct icmphdr *r;
		size_t off = 0;

		if (n < 0) {
			printf("c ping %s: seq %d: %s\n", mode, seq, strerror(errno));
			return -1;
		}
		if (raw)	/* skip the IPv4 header: ihl counts 32-bit words */
			off = (size_t)(((struct iphdr *)buf)->ihl * 4);
		r = (struct icmphdr *)(buf + off);
		if (r->type != ICMP_ECHOREPLY || ntohs(r->un.echo.sequence) != seq)
			continue;
		if (raw && ntohs(r->un.echo.id) != id)
			continue;	/* the reply to another ping process */
		clock_gettime(CLOCK_MONOTONIC, &t1);
		printf("c ping %s: %zd bytes from %s: id=%u seq=%d%s time=%.3f ms\n",
		       mode, n, host, ntohs(r->un.echo.id), seq,
		       raw ? " (incl. 20-byte IP header)" : "",
		       (double)(t1.tv_sec - t0->tv_sec) * 1e3 +
		       (double)(t1.tv_nsec - t0->tv_nsec) / 1e6);
		return 0;
	}
}

int main(int argc, char **argv)
{
	struct sockaddr_in to = { .sin_family = AF_INET };
	struct timeval tv = { .tv_sec = 1 };
	int raw, fd, count;
	uint16_t id = (uint16_t)getpid();

	if (argc != 4 || inet_pton(AF_INET, argv[2], &to.sin_addr) != 1) {
		fprintf(stderr, "usage: ping raw|dgram HOST COUNT\n");
		return 2;
	}
	raw = !strcmp(argv[1], "raw");
	count = atoi(argv[3]);
	fd = socket(AF_INET, (raw ? SOCK_RAW : SOCK_DGRAM) | SOCK_CLOEXEC, IPPROTO_ICMP);
	if (fd < 0) {
		printf("c ping %s: socket: %s (uid %u, gid %u)\n", argv[1],
		       strerror(errno), getuid(), getgid());
		return 1;
	}
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	for (int seq = 1; seq <= count; seq++) {
		char pkt[64] = { 0 };
		struct icmphdr *ic = (struct icmphdr *)pkt;
		struct timespec t0;

		ic->type = ICMP_ECHO;
		ic->un.echo.id = htons(id);	/* overwritten by the kernel for dgram */
		ic->un.echo.sequence = htons((uint16_t)seq);
		memcpy(pkt + sizeof(*ic), "netprog ping payload", 20);
		ic->checksum = csum(pkt, sizeof(pkt));	/* recomputed for dgram */
		clock_gettime(CLOCK_MONOTONIC, &t0);
		if (sendto(fd, pkt, sizeof(pkt), 0,
			   (struct sockaddr *)&to, sizeof(to)) < 0)
			die("sendto");
		wait_reply(fd, raw, id, seq, argv[1], argv[2], &t0);
	}
	close(fd);
	return 0;
}
