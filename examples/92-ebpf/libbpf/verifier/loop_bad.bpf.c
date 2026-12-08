// SPDX-License-Identifier: GPL-2.0
/* loop_bad.bpf.c - REJECTED: a loop whose bound comes from a syscall argument.
 * Since 5.3 bounded loops are accepted, but the verifier must PROVE termination by
 * walking every iteration; with an unknown 64-bit bound it gives up after
 * 1,000,000 processed instructions ("BPF program is too large").
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>

char LICENSE[] SEC("license") = "GPL";

__u64 sum = 0;

SEC("tracepoint/syscalls/sys_enter_read")
int loop_bad(struct trace_event_raw_sys_enter *ctx)
{
	u64 n = ctx->args[2];			/* read() count: unknown */

	for (u64 i = 0; i < n; i++)		/* BUG for the verifier: no constant bound */
		sum ^= i * 7;
	return 0;
}
