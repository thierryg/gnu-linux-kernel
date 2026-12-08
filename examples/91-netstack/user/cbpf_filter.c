// SPDX-License-Identifier: BSD-3-Clause
/*
 * cbpf_filter.c - a classic BPF socket filter (SO_ATTACH_FILTER) on an
 * AF_PACKET socket. The program is "tcpdump -dd udp dst port 7777": the
 * kernel converts it to eBPF and JITs it; packets it rejects are never
 * queued to the socket. A second, unfiltered socket counts everything.
 *   cbpf_filter IFNAME SECONDS
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <poll.h>
#include <time.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <net/if.h>
#include <linux/filter.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <sys/socket.h>

static struct sock_filter udp7777[] = {	/* tcpdump -dd -y EN10MB ... */
	{ 0x28, 0, 0, 0x0000000c },
	{ 0x15, 0, 4, 0x000086dd },
	{ 0x30, 0, 0, 0x00000014 },
	{ 0x15, 0, 11, 0x00000011 },
	{ 0x28, 0, 0, 0x00000038 },
	{ 0x15, 8, 9, 0x00001e61 },
	{ 0x15, 0, 8, 0x00000800 },
	{ 0x30, 0, 0, 0x00000017 },
	{ 0x15, 0, 6, 0x00000011 },
	{ 0x28, 0, 0, 0x00000014 },
	{ 0x45, 4, 0, 0x00001fff },
	{ 0xb1, 0, 0, 0x0000000e },
	{ 0x48, 0, 0, 0x00000010 },
	{ 0x15, 0, 1, 0x00001e61 },
	{ 0x6, 0, 0, 0x00040000 },
	{ 0x6, 0, 0, 0x00000000 },
};

static int packet_socket(const char *ifname)
{
	struct sockaddr_ll sll = { .sll_family = AF_PACKET,
				   .sll_protocol = htons(ETH_P_ALL),
				   .sll_ifindex = if_nametoindex(ifname) };
	int fd = socket(AF_PACKET, SOCK_RAW | SOCK_NONBLOCK, htons(ETH_P_ALL));

	if (fd < 0 || bind(fd, (struct sockaddr *)&sll, sizeof(sll)) < 0) {
		perror("AF_PACKET socket");
		exit(1);
	}
	return fd;
}

int main(int argc, char **argv)
{
	const char *ifname = argc > 1 ? argv[1] : "lo";
	int secs = argc > 2 ? atoi(argv[2]) : 3;
	struct sock_fprog prog = { .len = sizeof(udp7777) / sizeof(udp7777[0]),
				   .filter = udp7777 };
	struct pollfd pfd[2];
	long count[2] = { 0, 0 };
	time_t end = time(NULL) + secs;
	char buf[2048];
	int i;

	pfd[0].fd = packet_socket(ifname);	/* unfiltered */
	pfd[1].fd = packet_socket(ifname);	/* filtered */
	/* Packets queued between socket() and SO_ATTACH_FILTER bypassed the
	 * filter: the usual trick is to drain the socket after attaching. */
	if (setsockopt(pfd[1].fd, SOL_SOCKET, SO_ATTACH_FILTER, &prog,
		       sizeof(prog)) < 0) {
		perror("SO_ATTACH_FILTER");
		return 1;
	}
	while (recv(pfd[1].fd, buf, sizeof(buf), 0) > 0)
		;
	printf("filter: %u classic BPF instructions attached on %s\n",
	       prog.len, ifname);
	fflush(stdout);
	pfd[0].events = pfd[1].events = POLLIN;
	while (time(NULL) < end) {
		if (poll(pfd, 2, 200) <= 0)
			continue;
		for (i = 0; i < 2; i++)
			while (recv(pfd[i].fd, buf, sizeof(buf), 0) > 0)
				count[i]++;
	}
	printf("unfiltered socket: %ld packets, filtered socket: %ld packets\n",
	       count[0], count[1]);
	return 0;
}
