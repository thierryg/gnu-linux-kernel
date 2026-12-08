// SPDX-License-Identifier: GPL-2.0
/* tcpca.bpf.c - a TCP congestion control algorithm written in BPF (struct_ops, 5.6).
 * "bpf_lab_reno": Reno, built from the kernel's own Reno pieces exported as kfuncs
 * (tcp_reno_ssthresh, tcp_reno_cong_avoid, tcp_reno_undo_cwnd: net/ipv4/bpf_tcp_ca.c),
 * plus counters. Registering the struct_ops map (bpftool struct_ops register) adds it
 * to tcp_available_congestion_control; sockets select it with TCP_CONGESTION or the
 * net.ipv4.tcp_congestion_control sysctl.
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_tracing.h>

char LICENSE[] SEC("license") = "GPL";

extern __u32 tcp_reno_ssthresh(struct sock *sk) __ksym;
extern void tcp_reno_cong_avoid(struct sock *sk, __u32 ack, __u32 acked) __ksym;
extern __u32 tcp_reno_undo_cwnd(struct sock *sk) __ksym;

__u64 n_init = 0, n_cong_avoid = 0, n_ssthresh = 0;

SEC("struct_ops")
void BPF_PROG(lab_init, struct sock *sk)
{
	__sync_fetch_and_add(&n_init, 1);
}

SEC("struct_ops")
__u32 BPF_PROG(lab_ssthresh, struct sock *sk)
{
	__sync_fetch_and_add(&n_ssthresh, 1);
	return tcp_reno_ssthresh(sk);
}

SEC("struct_ops")
void BPF_PROG(lab_cong_avoid, struct sock *sk, __u32 ack, __u32 acked)
{
	__sync_fetch_and_add(&n_cong_avoid, 1);
	tcp_reno_cong_avoid(sk, ack, acked);
}

SEC("struct_ops")
__u32 BPF_PROG(lab_undo_cwnd, struct sock *sk)
{
	return tcp_reno_undo_cwnd(sk);
}

SEC(".struct_ops.link")
struct tcp_congestion_ops lab_reno = {
	.init		= (void *)lab_init,
	.ssthresh	= (void *)lab_ssthresh,
	.cong_avoid	= (void *)lab_cong_avoid,
	.undo_cwnd	= (void *)lab_undo_cwnd,
	.name		= "bpf_lab_reno",
};
