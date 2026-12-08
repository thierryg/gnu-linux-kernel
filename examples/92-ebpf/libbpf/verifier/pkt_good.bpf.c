// SPDX-License-Identifier: GPL-2.0
/* pkt_good.bpf.c - the fix: compare the end of the header with data_end first. */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>

char LICENSE[] SEC("license") = "GPL";

SEC("xdp")
int proto_good(struct xdp_md *ctx)
{
	unsigned char *data = (void *)(long)ctx->data;
	unsigned char *end = (void *)(long)ctx->data_end;
	struct iphdr *ip = (void *)(data + sizeof(struct ethhdr));

	if ((void *)(ip + 1) > (void *)end)
		return XDP_PASS;
	if (ip->protocol == 1)
		return XDP_DROP;
	return XDP_PASS;
}
