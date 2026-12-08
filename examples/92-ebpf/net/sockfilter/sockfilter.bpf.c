// SPDX-License-Identifier: GPL-2.0
/* sockfilter.bpf.c - eBPF socket filter (BPF_PROG_TYPE_SOCKET_FILTER, 3.19), the
 * modern form of what OSP005 called sk_run_filter(): the return value is the number of
 * bytes of the packet to keep (0 = drop for this socket only; the packet still goes
 * on through the stack). Keeps ICMP only and counts packets per IP protocol.
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>

char LICENSE[] SEC("license") = "GPL";

struct {
	__uint(type, BPF_MAP_TYPE_ARRAY);
	__uint(max_entries, 256);
	__type(key, __u32);
	__type(value, __u64);
} proto_count SEC(".maps");

SEC("socket")
int icmp_only(struct __sk_buff *skb)
{
	__u8 proto = 0;
	__u64 *c;
	__u32 key;

	if (skb->protocol != __builtin_bswap16(0x0800))
		return 0;
	/* AF_PACKET socket: offset 0 = Ethernet header; IP protocol at 14 + 9 */
	if (bpf_skb_load_bytes(skb, 14 + 9, &proto, 1))
		return 0;
	key = proto;
	c = bpf_map_lookup_elem(&proto_count, &key);
	if (c)
		__sync_fetch_and_add(c, 1);
	return proto == IPPROTO_ICMP ? skb->len : 0;
}
