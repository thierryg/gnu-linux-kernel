// SPDX-License-Identifier: GPL-2.0
/* xdp_actions.bpf.c - the other XDP verdicts, one program per ELF section:
 *   xdp_pass   : XDP_PASS everything (needed on a veth peer to receive XDP_TX/REDIRECT
 *                frames: veth then runs in NAPI mode)
 *   xdp_pong   : answer ICMP echo requests directly from XDP with XDP_TX (swap MAC
 *                and IP addresses, type 8 -> 0, incremental checksum update)
 *   xdp_redir  : XDP_REDIRECT every IPv4 frame to the interface stored in a DEVMAP
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_endian.h>

#define ETH_P_IP 0x0800
#define ETH_ALEN 6
#define ICMP_ECHOREPLY 0	/* uapi <linux/icmp.h> macros: not in BTF */
#define ICMP_ECHO 8
char LICENSE[] SEC("license") = "GPL";

__u64 pong_count = 0, redir_count = 0;

SEC("xdp")
int xdp_pass(struct xdp_md *ctx)
{
	return XDP_PASS;
}

SEC("xdp")
int xdp_pong(struct xdp_md *ctx)
{
	void *data = (void *)(long)ctx->data, *end = (void *)(long)ctx->data_end;
	struct ethhdr *eth = data;
	struct iphdr *ip = (void *)(eth + 1);
	struct icmphdr *icmp = (void *)(ip + 1);
	unsigned char mac[ETH_ALEN];
	__u32 addr;
	__u32 csum;

	if ((void *)(icmp + 1) > end || eth->h_proto != bpf_htons(ETH_P_IP) ||
	    ip->ihl != 5 || ip->protocol != IPPROTO_ICMP || icmp->type != ICMP_ECHO)
		return XDP_PASS;
	__builtin_memcpy(mac, eth->h_dest, ETH_ALEN);		/* swap MACs */
	__builtin_memcpy(eth->h_dest, eth->h_source, ETH_ALEN);
	__builtin_memcpy(eth->h_source, mac, ETH_ALEN);
	addr = ip->saddr;					/* swap IPs: IP csum unchanged */
	ip->saddr = ip->daddr;
	ip->daddr = addr;
	icmp->type = ICMP_ECHOREPLY;				/* RFC 1624 update: -8 << 8 */
	csum = (__u16)~bpf_ntohs(icmp->checksum) + (__u16)~(ICMP_ECHO << 8)
	       + (ICMP_ECHOREPLY << 8);
	csum = (csum & 0xffff) + (csum >> 16);
	csum = (csum & 0xffff) + (csum >> 16);
	icmp->checksum = bpf_htons(~csum & 0xffff);
	__sync_fetch_and_add(&pong_count, 1);
	return XDP_TX;					/* back out of the same interface */
}

struct {
	__uint(type, BPF_MAP_TYPE_DEVMAP);
	__uint(max_entries, 1);
	__type(key, __u32);
	__type(value, __u32);				/* target ifindex */
} tx_port SEC(".maps");

SEC("xdp")
int xdp_redir(struct xdp_md *ctx)
{
	void *data = (void *)(long)ctx->data, *end = (void *)(long)ctx->data_end;
	struct ethhdr *eth = data;

	if ((void *)(eth + 1) > end || eth->h_proto != bpf_htons(ETH_P_IP))
		return XDP_PASS;
	__sync_fetch_and_add(&redir_count, 1);
	/* flags = XDP_PASS: the action returned if the map slot is empty */
	return bpf_redirect_map(&tx_port, 0, XDP_PASS);
}
