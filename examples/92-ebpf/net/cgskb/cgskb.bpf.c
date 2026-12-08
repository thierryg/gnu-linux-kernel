// SPDX-License-Identifier: GPL-2.0
/* cgskb.bpf.c - per-cgroup egress accounting and filtering (BPF_PROG_TYPE_CGROUP_SKB,
 * 4.10). Runs for every packet sent by a socket that belongs to the cgroup (or a
 * descendant), at the IP layer: skb->data starts at the IP header. Return 1 = allow,
 * 0 = drop (the sender gets EPERM).
 * Policy: count everything; drop UDP packets to port 9999.
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_endian.h>

char LICENSE[] SEC("license") = "GPL";

__u64 egress_pkts = 0, egress_bytes = 0, dropped = 0;

SEC("cgroup_skb/egress")
int egress(struct __sk_buff *skb)
{
	struct iphdr ip;
	struct udphdr udp;

	__sync_fetch_and_add(&egress_pkts, 1);
	__sync_fetch_and_add(&egress_bytes, skb->len);
	if (skb->protocol != bpf_htons(0x0800) || bpf_skb_load_bytes(skb, 0, &ip, sizeof(ip)))
		return 1;
	if (ip.protocol == IPPROTO_UDP &&
	    !bpf_skb_load_bytes(skb, ip.ihl * 4, &udp, sizeof(udp)) &&
	    udp.dest == bpf_htons(9999)) {
		__sync_fetch_and_add(&dropped, 1);
		return 0;
	}
	return 1;
}
