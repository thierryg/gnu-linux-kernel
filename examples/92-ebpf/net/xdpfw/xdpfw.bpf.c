// SPDX-License-Identifier: GPL-2.0
/* xdpfw.bpf.c - XDP firewall: drop IPv4 packets whose source address is in the
 * "blocked" hash map (managed from user space), count packets/bytes per XDP action.
 * XDP runs in the driver's receive path before any sk_buff is allocated (native
 * mode) or right after (generic mode, netif_receive_skb -> do_xdp_generic()).
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_endian.h>
#include "xdpfw.h"

#define ETH_P_IP 0x0800
char LICENSE[] SEC("license") = "GPL";

struct {
	__uint(type, BPF_MAP_TYPE_HASH);
	__uint(max_entries, 1024);
	__type(key, __u32);			/* IPv4 source address, network order */
	__type(value, __u64);			/* packets dropped for this source */
	__uint(pinning, LIBBPF_PIN_BY_NAME);	/* pinned in PIN_DIR by the loader */
} blocked SEC(".maps");

struct {
	__uint(type, BPF_MAP_TYPE_PERCPU_ARRAY);
	__uint(max_entries, XDP_REDIRECT + 1);
	__type(key, __u32);
	__type(value, struct act_stat);
	__uint(pinning, LIBBPF_PIN_BY_NAME);
} stats SEC(".maps");

static __always_inline int account(struct xdp_md *ctx, __u32 action)
{
	struct act_stat *s = bpf_map_lookup_elem(&stats, &action);

	if (s) {			/* per-CPU value: plain increments are safe */
		s->packets++;
		s->bytes += ctx->data_end - ctx->data;
	}
	return action;
}

SEC("xdp")
int xdp_firewall(struct xdp_md *ctx)
{
	void *data = (void *)(long)ctx->data;
	void *data_end = (void *)(long)ctx->data_end;
	struct ethhdr *eth = data;
	struct iphdr *ip;
	__u64 *hits;

	if ((void *)(eth + 1) > data_end)
		return account(ctx, XDP_ABORTED);	/* runt frame */
	if (eth->h_proto != bpf_htons(ETH_P_IP))
		return account(ctx, XDP_PASS);		/* ARP, IPv6...: not our job */
	ip = (void *)(eth + 1);
	if ((void *)(ip + 1) > data_end)
		return account(ctx, XDP_ABORTED);
	hits = bpf_map_lookup_elem(&blocked, &ip->saddr);
	if (hits) {
		__sync_fetch_and_add(hits, 1);		/* shared between CPUs: atomic */
		return account(ctx, XDP_DROP);
	}
	return account(ctx, XDP_PASS);
}
