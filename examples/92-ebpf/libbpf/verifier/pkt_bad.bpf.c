// SPDX-License-Identifier: GPL-2.0
/* pkt_bad.bpf.c - REJECTED: reads the IPv4 protocol byte without proving that the
 * packet is long enough. Every packet access must be dominated by a comparison
 * against data_end ("invalid access to packet").
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>

char LICENSE[] SEC("license") = "GPL";

SEC("xdp")
int proto_bad(struct xdp_md *ctx)
{
	unsigned char *data = (void *)(long)ctx->data;
	struct iphdr *ip = (void *)(data + sizeof(struct ethhdr));

	if (ip->protocol == 1)		/* BUG: no bounds check */
		return XDP_DROP;
	return XDP_PASS;
}
