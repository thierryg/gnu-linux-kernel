// SPDX-License-Identifier: GPL-2.0
/* tccount.bpf.c - traffic counters at the tc hook, per (ethertype, IP protocol, dir).
 * Two attach flavors for the same logic:
 *  SEC("tc")          : classic cls_bpf in direct-action mode under a clsact qdisc
 *                       (tc filter add dev X ingress bpf da obj tccount.bpf.o sec tc)
 *  SEC("tcx/ingress") : tcx (6.6), qdisc-less multi-program attachment owned by a BPF
 *                       link (bpf_program__attach_tcx()); verdicts TCX_NEXT/PASS/DROP.
 * The context is a struct __sk_buff: unlike XDP, the sk_buff already exists here and
 * both ingress and egress can be seen.
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_endian.h>
#include "tccount.h"

#define ETH_P_IP 0x0800
#define TC_ACT_OK 0
char LICENSE[] SEC("license") = "GPL";

struct {
	__uint(type, BPF_MAP_TYPE_HASH);
	__uint(max_entries, 256);
	__type(key, struct pkey);
	__type(value, struct pval);
} counts SEC(".maps");

static __always_inline void count(struct __sk_buff *skb, unsigned char dir)
{
	struct pkey k = { .eth_proto = bpf_ntohs(skb->protocol), .dir = dir };
	struct pval *v, zero = {};
	struct iphdr ip;

	if (k.eth_proto == ETH_P_IP &&
	    !bpf_skb_load_bytes(skb, sizeof(struct ethhdr), &ip, sizeof(ip)))
		k.ip_proto = ip.protocol;	/* copy: works even for non-linear skbs */
	v = bpf_map_lookup_elem(&counts, &k);
	if (!v) {
		bpf_map_update_elem(&counts, &k, &zero, BPF_NOEXIST);
		v = bpf_map_lookup_elem(&counts, &k);
		if (!v)
			return;
	}
	__sync_fetch_and_add(&v->packets, 1);
	__sync_fetch_and_add(&v->bytes, skb->len);
}

SEC("tc")
int tc_count(struct __sk_buff *skb)
{
	count(skb, skb->ingress_ifindex ? 0 : 1);	/* 0 ingress, 1 egress */
	return TC_ACT_OK;
}

SEC("tcx/ingress")
int tcx_count(struct __sk_buff *skb)
{
	count(skb, 2);					/* 2 = tcx ingress */
	return TCX_NEXT;		/* let the next program (or the stack) decide */
}
