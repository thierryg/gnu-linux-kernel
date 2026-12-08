// SPDX-License-Identifier: GPL-2.0
/*
 * xdp_count.bpf.c - an XDP program, run by the driver before any sk_buff
 * exists. It counts frames per protocol in a per-CPU array map, drops UDP to
 * port 7777 (XDP_DROP) and passes everything else (XDP_PASS).
 *   clang -O2 -g -target bpf -c xdp_count.bpf.c -o xdp_count.bpf.o
 *   ip link set dev IF xdp obj xdp_count.bpf.o sec xdp
 */
#include <linux/bpf.h>
#include <linux/if_ether.h>
#include <linux/in.h>
#include <linux/ip.h>
#include <linux/udp.h>
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_endian.h>

enum { C_ICMP, C_TCP, C_UDP, C_OTHER, C_DROP, C_MAX };

struct {
	__uint(type, BPF_MAP_TYPE_PERCPU_ARRAY);
	__uint(max_entries, C_MAX);
	__type(key, __u32);
	__type(value, __u64);
} xdp_stats SEC(".maps");

static __always_inline void count(__u32 idx)
{
	__u64 *v = bpf_map_lookup_elem(&xdp_stats, &idx);

	if (v)
		*v += 1;	/* per-CPU slot: no atomic needed */
}

SEC("xdp")
int xdp_count(struct xdp_md *ctx)
{
	void *data = (void *)(long)ctx->data;
	void *end = (void *)(long)ctx->data_end;
	struct ethhdr *eth = data;
	struct iphdr *ip;
	struct udphdr *udp;

	/* every access must be proven in bounds, or the verifier rejects us */
	if ((void *)(eth + 1) > end || eth->h_proto != bpf_htons(ETH_P_IP))
		return XDP_PASS;
	ip = (void *)(eth + 1);
	if ((void *)(ip + 1) > end)
		return XDP_PASS;
	switch (ip->protocol) {
	case IPPROTO_ICMP:
		count(C_ICMP);
		return XDP_PASS;
	case IPPROTO_TCP:
		count(C_TCP);
		return XDP_PASS;
	case IPPROTO_UDP:
		count(C_UDP);
		break;
	default:
		count(C_OTHER);
		return XDP_PASS;
	}
	udp = (void *)ip + ip->ihl * 4;
	if ((void *)(udp + 1) > end)
		return XDP_PASS;
	if (udp->dest == bpf_htons(7777)) {
		count(C_DROP);
		return XDP_DROP;
	}
	return XDP_PASS;
}

char LICENSE[] SEC("license") = "GPL";
