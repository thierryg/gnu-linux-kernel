// SPDX-License-Identifier: GPL-2.0
/* sockmap.bpf.c - socket-to-socket redirection with a SOCKHASH (4.14/4.18).
 *  sockops (cgroup):  when a TCP connection on port 5555 becomes established (both
 *                     ends, loopback), store the socket in the SOCKHASH under its
 *                     4-tuple.
 *  sk_msg (map):      for every sendmsg() on a socket of the map, look up the PEER's
 *                     4-tuple and move the data straight into the peer's receive queue
 *                     (BPF_F_INGRESS): no TCP segmentation, no loopback device, no IP.
 * This is the mechanism service meshes (Cilium, ...) use to short-cut local proxies.
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_endian.h>

char LICENSE[] SEC("license") = "GPL";

#define PORT 5555
#define AF_INET 2

struct sock_key { __u32 sip, dip, sport, dport; };	/* ports in host order */

struct {
	__uint(type, BPF_MAP_TYPE_SOCKHASH);
	__uint(max_entries, 64);
	__type(key, struct sock_key);
	__type(value, __u64);			/* user space would put socket fds here */
} socks SEC(".maps");

__u64 added = 0, redirected = 0, redirected_bytes = 0;

SEC("sockops")
int add_established(struct bpf_sock_ops *skops)
{
	struct sock_key k;

	if (skops->family != AF_INET)
		return 0;
	if (skops->op != BPF_SOCK_OPS_ACTIVE_ESTABLISHED_CB &&
	    skops->op != BPF_SOCK_OPS_PASSIVE_ESTABLISHED_CB)
		return 0;
	k.sip = skops->local_ip4;
	k.dip = skops->remote_ip4;
	k.sport = skops->local_port;			/* host order */
	k.dport = bpf_ntohl(skops->remote_port);	/* network order in the upper half */
	if (k.sport != PORT && k.dport != PORT)
		return 0;
	if (!bpf_sock_hash_update(skops, &socks, &k, BPF_NOEXIST))
		__sync_fetch_and_add(&added, 1);
	return 0;
}

SEC("sk_msg")
int redirect_to_peer(struct sk_msg_md *msg)
{
	struct sock_key peer = {
		.sip = msg->remote_ip4,
		.dip = msg->local_ip4,
		.sport = bpf_ntohl(msg->remote_port),
		.dport = msg->local_port,
	};
	long ret = bpf_msg_redirect_hash(msg, &socks, &peer, BPF_F_INGRESS);

	if (ret == SK_PASS) {
		__sync_fetch_and_add(&redirected, 1);
		__sync_fetch_and_add(&redirected_bytes, msg->size);
	}
	return ret;
}
