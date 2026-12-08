// SPDX-License-Identifier: GPL-2.0
/* hello.bpf.c - the smallest useful libbpf program: one tracepoint, one global
 * variable, one bpf_printk() (written to /sys/kernel/tracing/trace_pipe).
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>

char LICENSE[] SEC("license") = "GPL";	/* GPL-only helpers need a GPL license */

__u64 calls = 0;			/* .bss map, visible from user space */
const volatile int my_pid = 0;		/* .rodata, set before load */

SEC("tp/syscalls/sys_enter_execve")
int hello(struct trace_event_raw_sys_enter *ctx)
{
	if (my_pid && (bpf_get_current_pid_tgid() >> 32) == my_pid)
		return 0;			/* ignore ourselves */
	__sync_fetch_and_add(&calls, 1);
	bpf_printk("execve #%llu: %s", calls, (const char *)ctx->args[0]);
	return 0;
}
