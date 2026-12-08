// SPDX-License-Identifier: BSD-3-Clause
/* tccount.c - attach tcx_count to IFACE ingress with a tcx BPF link, run for N s,
 * print the counters. usage: tccount IFACE SECONDS
 */
#include <net/if.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <bpf/bpf.h>
#include <bpf/libbpf.h>
#include "tccount.h"
#include "tccount.skel.h"

int main(int argc, char **argv)
{
	LIBBPF_OPTS(bpf_tcx_opts, to);
	struct tccount_bpf *skel;
	struct bpf_link *link;
	struct pkey k, *prev = NULL, next;
	struct pval v;
	int ifindex, fd;
	static const char *dirs[] = { "tc-ingress", "tc-egress", "tcx-ingress" };

	if (argc < 3 || !(ifindex = if_nametoindex(argv[1]))) return 1;
	skel = tccount_bpf__open_and_load();
	if (!skel) return 1;
	link = bpf_program__attach_tcx(skel->progs.tcx_count, ifindex, &to);
	if (!link) { perror("attach_tcx"); return 1; }
	printf("tcx program attached to %s ingress (link fd %d)\n", argv[1], bpf_link__fd(link));
	fflush(stdout);
	sleep(atoi(argv[2]));
	fd = bpf_map__fd(skel->maps.counts);
	while (!bpf_map_get_next_key(fd, prev, &next)) {
		bpf_map_lookup_elem(fd, &next, &v);
		printf("  %-11s ethertype 0x%04x ipproto %3u : %5llu pkts %8llu bytes\n",
		       dirs[next.dir], next.eth_proto, next.ip_proto, v.packets, v.bytes);
		k = next; prev = &k;
	}
	bpf_link__destroy(link);
	tccount_bpf__destroy(skel);
	return 0;
}
