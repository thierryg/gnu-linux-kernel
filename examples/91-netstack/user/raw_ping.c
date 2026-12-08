// SPDX-License-Identifier: BSD-3-Clause
/*
 * raw_ping.c - ICMP echo the two ways Linux allows:
 *   raw   : socket(AF_INET, SOCK_RAW, IPPROTO_ICMP), needs CAP_NET_RAW; we
 *           build the ICMP header and checksum, replies include the IP header.
 *   dgram : socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP), the "ping socket"
 *           (2.6.39), allowed to groups in net.ipv4.ping_group_range; the
 *           kernel sets the identifier and the checksum.
 *   raw_ping raw|dgram ADDRESS COUNT
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/ip.h>
#include <netinet/ip_icmp.h>
#include <sys/socket.h>

static unsigned short csum(const void *data, int len)
{
	const unsigned short *p = data;
	unsigned int sum = 0;

	for (; len > 1; len -= 2)
		sum += *p++;
	if (len)
		sum += *(const unsigned char *)p;
	sum = (sum >> 16) + (sum & 0xffff);
	sum += sum >> 16;
	return ~sum;
}

static double now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

int main(int argc, char **argv)
{
	int raw, fd, seq, count;
	struct sockaddr_in dst = { .sin_family = AF_INET };
	struct timeval tv = { .tv_sec = 2 };

	if (argc < 4)
		return 2;
	raw = !strcmp(argv[1], "raw");
	count = atoi(argv[3]);
	inet_pton(AF_INET, argv[2], &dst.sin_addr);
	fd = socket(AF_INET, raw ? SOCK_RAW : SOCK_DGRAM, IPPROTO_ICMP);
	if (fd < 0) {
		perror("socket");
		return 1;
	}
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

	for (seq = 1; seq <= count; seq++) {
		unsigned char pkt[64], buf[1500];
		struct icmphdr *icmp = (struct icmphdr *)pkt;
		const struct icmphdr *rep;
		int ttl = -1;
		ssize_t n;
		double t0;

		memset(pkt, 0, sizeof(pkt));
		icmp->type = ICMP_ECHO;
		icmp->un.echo.id = htons(getpid() & 0xffff); /* dgram: replaced */
		icmp->un.echo.sequence = htons(seq);
		strcpy((char *)pkt + sizeof(*icmp), "kernel 7.3 ping");
		if (raw)
			icmp->checksum = csum(pkt, sizeof(pkt));
		t0 = now_ms();
		sendto(fd, pkt, sizeof(pkt), 0, (struct sockaddr *)&dst, sizeof(dst));
		for (;;) {
			n = recv(fd, buf, sizeof(buf), 0);
			if (n < 0) {
				printf("seq %d: timeout\n", seq);
				break;
			}
			if (raw) {	/* raw ICMP sockets see the IP header */
				const struct iphdr *ip = (const struct iphdr *)buf;

				rep = (const struct icmphdr *)(buf + ip->ihl * 4);
				ttl = ip->ttl;
				if (rep->type != ICMP_ECHOREPLY ||
				    rep->un.echo.id != icmp->un.echo.id)
					continue;	/* someone else's ICMP */
			} else {
				rep = (const struct icmphdr *)buf;
			}
			printf("%s: %zd bytes from %s: type %d seq %d%s%.0d time %.3f ms\n",
			       argv[1], n, argv[2], rep->type,
			       ntohs(rep->un.echo.sequence), raw ? " ttl " : "",
			       raw ? ttl : 0, now_ms() - t0);
			break;
		}
	}
	close(fd);
	return 0;
}
