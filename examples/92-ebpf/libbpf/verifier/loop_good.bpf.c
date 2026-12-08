// SPDX-License-Identifier: GPL-2.0
/* loop_good.bpf.c - two fixes for loop_bad:
 *  1. a constant upper bound (verifier walks at most 64 iterations);
 *  2. bpf_loop() (5.17): the helper runs the callback up to 1<<23 times and the
 *     verifier checks the callback body only once.
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>

char LICENSE[] SEC("license") = "GPL";

__u64 sum = 0, sum2 = 0;

static long add_one(u64 i, void *ctx)
{
	sum2 ^= i * 7;
	return 0;		/* 0 = continue, 1 = break */
}

SEC("tracepoint/syscalls/sys_enter_read")
int loop_good(struct trace_event_raw_sys_enter *ctx)
{
	u64 n = ctx->args[2];

	for (u64 i = 0; i < n && i < 64; i++)	/* fix 1: constant bound */
		sum ^= i * 7;
	bpf_loop(n & 0xffff, add_one, NULL, 0);	/* fix 2: helper-driven loop */
	return 0;
}
