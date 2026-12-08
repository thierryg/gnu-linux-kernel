// SPDX-License-Identifier: BSD-3-Clause
/* sockfilter.c - the same "ICMP only" filter on an AF_PACKET socket, twice:
 *   cbpf : classic BPF (1992 BSD Packet Filter) attached with SO_ATTACH_FILTER; the
 *          program is the output of "tcpdump -dd icmp" (the kernel converts it to
 *          eBPF internally since 3.15 and JITs it)
 *   ebpf : the eBPF program of sockfilter.bpf.c attached with SO_ATTACH_BPF (3.19)
 * usage: sockfilter cbpf|ebpf IFACE SECONDS
 */
#include <arpa/inet.h>
#include <linux/filter.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <net/if.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include <bpf/bpf.h>
#include <bpf/libbpf.h>
#include "sockfilter.skel.h"

/* tcpdump -dd icmp */
static struct sock_filter icmp_code[] = {
	{ 0x28, 0, 0, 0x0000000c },
	{ 0x15, 0, 3, 0x00000800 },
	{ 0x30, 0, 0, 0x00000017 },
	{ 0x15, 0, 1, 0x00000001 },
	{ 0x6, 0, 0, 0x00040000 },
	{ 0x6, 0, 0, 0x00000000 },
};

int main(int argc, char **argv)
{
	struct sock_fprog fprog = { .len = sizeof(icmp_code) / sizeof(icmp_code[0]),
				    .filter = icmp_code };
	struct sockaddr_ll sll = { .sll_family = AF_PACKET, .sll_protocol = htons(ETH_P_ALL) };
	struct sockfilter_bpf *skel = NULL;
	unsigned char buf[2048];
	int s, n = 0, ebpf;
	time_t end;

	if (argc < 4) return 1;
	ebpf = !strcmp(argv[1], "ebpf");
	s = socket(AF_PACKET, SOCK_RAW, htons(ETH_P_ALL));
	sll.sll_ifindex = if_nametoindex(argv[2]);
	if (s < 0 || bind(s, (struct sockaddr *)&sll, sizeof(sll))) {
		perror("socket");
		return 1;
	}
	if (ebpf) {
		int pfd;

		skel = sockfilter_bpf__open_and_load();
		if (!skel) return 1;
		pfd = bpf_program__fd(skel->progs.icmp_only);
		if (setsockopt(s, SOL_SOCKET, SO_ATTACH_BPF, &pfd, sizeof(pfd))) {
			perror("SO_ATTACH_BPF");
			return 1;
		}
	} else if (setsockopt(s, SOL_SOCKET, SO_ATTACH_FILTER, &fprog, sizeof(fprog))) {
		perror("SO_ATTACH_FILTER");
		return 1;
	}
	printf("%s filter attached on %s\n", ebpf ? "eBPF" : "classic BPF", argv[2]);
	fflush(stdout);
	end = time(NULL) + atoi(argv[3]);
	while (time(NULL) < end) {
		struct pollfd p = { .fd = s, .events = POLLIN };

		if (poll(&p, 1, 200) > 0 && recv(s, buf, sizeof(buf), 0) > 0)
			n++;
	}
	printf("%s: %d packets received (all ICMP)\n", argv[1], n);
	if (ebpf) {
		int fd = bpf_map__fd(skel->maps.proto_count);

		for (__u32 k = 0; k < 256; k++) {
			__u64 v;

			if (!bpf_map_lookup_elem(fd, &k, &v) && v)
				printf("  seen by the filter: ip proto %u: %llu\n", k, (unsigned long long)v);
		}
		sockfilter_bpf__destroy(skel);
	}
	close(s);
	return 0;
}
