// SPDX-License-Identifier: BSD-3-Clause
/*
 * afpsniff.c - a minimal packet sniffer on an AF_PACKET socket.
 *
 *   afpsniff -i IFACE [-c COUNT] [-t SECONDS] [-a]
 *     -a  ARP only: attach a classic BPF filter (what "tcpdump arp" does)
 *
 * The socket is a ptype_all tap (protocol ETH_P_ALL): it sees frames in
 * both directions. sll_pkttype tells which one (PACKET_OUTGOING = TX).
 */
#include <arpa/inet.h>
#include <errno.h>
#include <linux/filter.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <net/if.h>
#include <net/if_arp.h>
#include <netinet/ip.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static const char *pkttype(int t)
{
	switch (t) {
	case PACKET_HOST:	return "in ";
	case PACKET_BROADCAST:	return "bc ";
	case PACKET_MULTICAST:	return "mc ";
	case PACKET_OTHERHOST:	return "oth";
	case PACKET_OUTGOING:	return "out";
	default:		return "?  ";
	}
}

static void print_mac(const unsigned char *m)
{
	printf("%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
}

int main(int argc, char **argv)
{
	/* tcpdump -dd arp: load the EtherType (offset 12), compare, accept */
	struct sock_filter arp_code[] = {
		{ 0x28, 0, 0, 0x0000000c },
		{ 0x15, 0, 1, 0x00000806 },
		{ 0x06, 0, 0, 0x00040000 },
		{ 0x06, 0, 0, 0x00000000 },
	};
	struct sock_fprog arp_prog = { 4, arp_code };
	const char *ifname = NULL;
	int count = 10, secs = 5, arp_only = 0, n = 0, opt, fd;
	struct sockaddr_ll sll = { 0 };
	struct tpacket_stats st;
	socklen_t len;

	while ((opt = getopt(argc, argv, "i:c:t:a")) != -1) {
		switch (opt) {
		case 'i': ifname = optarg; break;
		case 'c': count = atoi(optarg); break;
		case 't': secs = atoi(optarg); break;
		case 'a': arp_only = 1; break;
		default:
			fprintf(stderr, "usage: %s -i IFACE [-c N] [-t S] [-a]\n", argv[0]);
			return 2;
		}
	}
	if (!ifname)
		return 2;

	fd = socket(AF_PACKET, SOCK_RAW, htons(ETH_P_ALL));
	if (fd < 0) {
		perror("socket(AF_PACKET)");
		return 1;
	}
	/* Attach the filter before bind() so that no frame slips through. */
	if (arp_only && setsockopt(fd, SOL_SOCKET, SO_ATTACH_FILTER, &arp_prog,
				   sizeof(arp_prog)) < 0) {
		perror("SO_ATTACH_FILTER");
		return 1;
	}
	sll.sll_family = AF_PACKET;
	sll.sll_protocol = htons(ETH_P_ALL);
	sll.sll_ifindex = if_nametoindex(ifname);
	if (!sll.sll_ifindex || bind(fd, (struct sockaddr *)&sll, sizeof(sll)) < 0) {
		perror("bind");
		return 1;
	}
	struct timeval tv = { .tv_sec = secs };
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

	while (n < count) {
		unsigned char buf[2048];
		struct sockaddr_ll from;
		socklen_t fl = sizeof(from);
		ssize_t r = recvfrom(fd, buf, sizeof(buf), 0,
				     (struct sockaddr *)&from, &fl);
		if (r < 0) {
			if (errno == EAGAIN)
				break;	/* timeout */
			perror("recvfrom");
			return 1;
		}
		if (r < ETH_HLEN)
			continue;
		struct ethhdr *eh = (struct ethhdr *)buf;
		unsigned short proto = ntohs(eh->h_proto);

		printf("%s %4zd ", pkttype(from.sll_pkttype), r);
		print_mac(eh->h_source);
		printf(" > ");
		print_mac(eh->h_dest);
		if (proto == ETH_P_ARP && r >= ETH_HLEN + 28) {
			const unsigned char *a = buf + ETH_HLEN;
			char sip[16], tip[16];

			inet_ntop(AF_INET, a + 14, sip, sizeof(sip));
			inet_ntop(AF_INET, a + 24, tip, sizeof(tip));
			if (a[7] == ARPOP_REQUEST)
				printf(" ARP who-has %s tell %s\n", tip, sip);
			else
				printf(" ARP reply %s is-at ...\n", sip);
		} else if (proto == ETH_P_IP && r >= ETH_HLEN + 20) {
			struct iphdr *ip = (struct iphdr *)(buf + ETH_HLEN);
			char s[16], d[16];

			inet_ntop(AF_INET, &ip->saddr, s, sizeof(s));
			inet_ntop(AF_INET, &ip->daddr, d, sizeof(d));
			printf(" IPv4 %s > %s proto %u\n", s, d, ip->protocol);
		} else {
			printf(" ethertype 0x%04x\n", proto);
		}
		n++;
	}
	len = sizeof(st);
	if (getsockopt(fd, SOL_PACKET, PACKET_STATISTICS, &st, &len) == 0)
		printf("frames printed %d, socket stats: packets %u drops %u\n", n,
		       st.tp_packets, st.tp_drops);
	close(fd);
	return 0;
}
