// SPDX-License-Identifier: BSD-3-Clause
/* xdpfw.c - control tool for the XDP firewall.
 *   xdpfw attach IFACE [skb|drv]   load, pin maps + link in /sys/fs/bpf/xdpfw, attach
 *   xdpfw block IP | unblock IP    edit the pinned "blocked" map
 *   xdpfw stats                    per-action counters and per-source drops
 *   xdpfw detach                   remove the pins: the link and maps go away
 * The XDP program stays attached after this process exits because its BPF link is
 * pinned in bpffs (a link is released when its last reference, fd or pin, goes away).
 */
#include <arpa/inet.h>
#include <errno.h>
#include <net/if.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <linux/if_link.h>
#include <bpf/bpf.h>
#include <bpf/libbpf.h>
#include "xdpfw.h"
#include "xdpfw.skel.h"

static const char *act_name[] = { "ABORTED", "DROP", "PASS", "TX", "REDIRECT" };

static int do_attach(const char *ifname, const char *mode)
{
	LIBBPF_OPTS(bpf_link_create_opts, lo);
	LIBBPF_OPTS(bpf_object_open_opts, oo, .pin_root_path = PIN_DIR);
	struct xdpfw_bpf *skel;
	int ifindex = if_nametoindex(ifname), lfd;

	if (!ifindex) { perror(ifname); return 1; }
	lo.flags = (mode && !strcmp(mode, "skb")) ? XDP_FLAGS_SKB_MODE :
		   (mode && !strcmp(mode, "drv")) ? XDP_FLAGS_DRV_MODE : 0;
	mkdir(PIN_DIR, 0700);			/* libbpf pins maps inside it */
	skel = xdpfw_bpf__open_opts(&oo);	/* maps with pinning: reuse or pin */
	if (!skel || xdpfw_bpf__load(skel)) { fprintf(stderr, "load failed\n"); return 1; }
	lfd = bpf_link_create(bpf_program__fd(skel->progs.xdp_firewall), ifindex, BPF_XDP, &lo);
	if (lfd < 0) { fprintf(stderr, "attach: %s\n", strerror(errno)); return 1; }
	if (bpf_obj_pin(lfd, PIN_DIR "/link")) { perror("pin link"); return 1; }
	printf("xdpfw: attached to %s (ifindex %d, %s mode), link id pinned at %s/link\n",
	       ifname, ifindex, lo.flags == XDP_FLAGS_SKB_MODE ? "generic" :
	       lo.flags == XDP_FLAGS_DRV_MODE ? "native" : "auto", PIN_DIR);
	xdpfw_bpf__destroy(skel);	/* the pins keep program, maps and link alive */
	return 0;
}

static int do_block(const char *ip, int add)
{
	int fd = bpf_obj_get(PIN_DIR "/blocked");
	__u32 addr;
	__u64 zero = 0;

	if (fd < 0 || inet_pton(AF_INET, ip, &addr) != 1) {
		fprintf(stderr, "bad map/ip\n");
		return 1;
	}
	if (add ? bpf_map_update_elem(fd, &addr, &zero, BPF_NOEXIST)
		: bpf_map_delete_elem(fd, &addr)) { perror("map"); return 1; }
	printf("xdpfw: %s %s\n", add ? "blocked" : "unblocked", ip);
	return 0;
}

static int do_stats(void)
{
	int sfd = bpf_obj_get(PIN_DIR "/stats"), bfd = bpf_obj_get(PIN_DIR "/blocked");
	int ncpu = libbpf_num_possible_cpus();
	struct act_stat v[ncpu];
	__u32 k, *prev = NULL, next;
	__u64 hits;
	char buf[INET_ADDRSTRLEN];

	if (sfd < 0 || bfd < 0) { perror("bpf_obj_get"); return 1; }
	for (k = 0; k <= XDP_REDIRECT; k++) {
		unsigned long long p = 0, b = 0;

		if (bpf_map_lookup_elem(sfd, &k, v)) continue;
		for (int c = 0; c < ncpu; c++) { p += v[c].packets; b += v[c].bytes; }
		printf("  XDP_%-9s %8llu pkts %10llu bytes\n", act_name[k], p, b);
	}
	while (!bpf_map_get_next_key(bfd, prev, &next)) {
		bpf_map_lookup_elem(bfd, &next, &hits);
		printf("  blocked %-15s dropped %llu\n", inet_ntop(AF_INET, &next, buf, sizeof(buf)),
		       (unsigned long long)hits);
		k = next; prev = &k;
	}
	return 0;
}

int main(int argc, char **argv)
{
	if (argc >= 3 && !strcmp(argv[1], "attach"))
		return do_attach(argv[2], argc > 3 ? argv[3] : NULL);
	if (argc == 3 && !strcmp(argv[1], "block")) return do_block(argv[2], 1);
	if (argc == 3 && !strcmp(argv[1], "unblock")) return do_block(argv[2], 0);
	if (argc == 2 && !strcmp(argv[1], "stats")) return do_stats();
	if (argc == 2 && !strcmp(argv[1], "detach")) {
		unlink(PIN_DIR "/link"); unlink(PIN_DIR "/blocked"); unlink(PIN_DIR "/stats");
		return rmdir(PIN_DIR) ? (perror("rmdir"), 1) : 0;
	}
	fprintf(stderr, "usage: xdpfw attach IFACE [skb|drv] | block IP | unblock IP |"
			" stats | detach\n");
	return 2;
}
