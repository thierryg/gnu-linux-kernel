// SPDX-License-Identifier: GPL-2.0
/* tcpbytes.bpf.c - per-process TCP bytes sent/received.
 *   TX: fexit/tcp_sendmsg  -> return value = bytes queued (or -errno)
 *   RX: kprobe/tcp_cleanup_rbuf(sk, copied) -> "copied" bytes read by the application
 * Two attach styles on purpose: fexit (BTF trampoline, typed args) and a classic kprobe
 * (int3 or ftrace-based, args from pt_regs via the BPF_KPROBE macro).
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_tracing.h>
#include "tcpbytes.h"

char LICENSE[] SEC("license") = "GPL";

struct {
	__uint(type, BPF_MAP_TYPE_HASH);
	__uint(max_entries, 4096);
	__type(key, u32);			/* tgid */
	__type(value, struct tcpstat);
} stats SEC(".maps");

static __always_inline struct tcpstat *get_stat(void)
{
	u32 pid = bpf_get_current_pid_tgid() >> 32;
	struct tcpstat zero = {}, *s;

	s = bpf_map_lookup_elem(&stats, &pid);
	if (s)
		return s;
	bpf_get_current_comm(zero.comm, sizeof(zero.comm));
	bpf_map_update_elem(&stats, &pid, &zero, BPF_NOEXIST);
	return bpf_map_lookup_elem(&stats, &pid);
}

SEC("fexit/tcp_sendmsg")
int BPF_PROG(tcp_sendmsg_exit, struct sock *sk, struct msghdr *msg, size_t size, int ret)
{
	struct tcpstat *s;

	if (ret <= 0)
		return 0;
	s = get_stat();
	if (s)
		__sync_fetch_and_add(&s->tx, ret);
	return 0;
}

SEC("kprobe/tcp_cleanup_rbuf")
int BPF_KPROBE(tcp_cleanup_rbuf_entry, struct sock *sk, int copied)
{
	struct tcpstat *s;

	if (copied <= 0)
		return 0;
	s = get_stat();
	if (s)
		__sync_fetch_and_add(&s->rx, copied);
	return 0;
}
