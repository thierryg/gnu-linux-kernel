// SPDX-License-Identifier: BSD-3-Clause
/*
 * sniff.c - minimal packet sniffer with an AF_PACKET socket (needs CAP_NET_RAW).
 *   sniff IFNAME COUNT
 * SOCK_RAW + ETH_P_ALL delivers whole Ethernet frames, in both directions,
 * from the tap point of dev_queue_xmit_nit() / __netif_receive_skb() (the same
 * place tcpdump uses; tcpdump adds a BPF filter and the TPACKET_V3 ring).
 */
#define _GNU_SOURCE
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <net/if.h>
#include <netinet/ip.h>
#include <sys/time.h>
#include "../../common/netutil.h"

static const char *pkttype[] = { "in-host", "broadcast", "multicast", "other-host",
				 "outgoing" };

int main(int argc, char **argv)
{
	struct sockaddr_ll ll = { .sll_family = AF_PACKET,
				  .sll_protocol = htons(ETH_P_ALL) };
	struct timeval tv = { .tv_sec = 3 };
	unsigned char f[2048];
	int fd, count;

	if (argc != 3) {
		fprintf(stderr, "usage: sniff IFNAME COUNT\n");
		return 2;
	}
	count = atoi(argv[2]);
	ll.sll_ifindex = (int)if_nametoindex(argv[1]);
	fd = socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC, htons(ETH_P_ALL));
	if (fd < 0)
		die("socket(AF_PACKET)");
	if (bind(fd, (struct sockaddr *)&ll, sizeof(ll)))	/* only this interface */
		die("bind");
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	for (int i = 0; i < count; i++) {
		struct sockaddr_ll from;
		socklen_t flen = sizeof(from);
		ssize_t n = recvfrom(fd, f, sizeof(f), 0,
				     (struct sockaddr *)&from, &flen);
		uint16_t type;

		if (n < 14)
			break;
		type = (uint16_t)(f[12] << 8 | f[13]);	/* EtherType, big endian */
		printf("c %-10s %02x:%02x:%02x:%02x:%02x:%02x > "
		       "%02x:%02x:%02x:%02x:%02x:%02x type 0x%04x len %zd",
		       from.sll_pkttype < 5 ? pkttype[from.sll_pkttype] : "?",
		       f[6], f[7], f[8], f[9], f[10], f[11],
		       f[0], f[1], f[2], f[3], f[4], f[5], type, n);
		if (type == ETH_P_IP) {
			struct iphdr *ip = (struct iphdr *)(f + 14);
			char s[16], d[16];

			inet_ntop(AF_INET, &ip->saddr, s, sizeof(s));
			inet_ntop(AF_INET, &ip->daddr, d, sizeof(d));
			printf(": IPv4 %s > %s proto %u ttl %u", s, d, ip->protocol,
			       ip->ttl);
		}
		printf("\n");
	}
	close(fd);
	return 0;
}
