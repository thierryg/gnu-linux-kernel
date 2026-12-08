// SPDX-License-Identifier: GPL-2.0
/* ufunc.bpf.c - uprobe + uretprobe on compute() in the user binary ucalc.
 * A uprobe is a breakpoint written into the page cache copy of the binary's text
 * (all processes mapping it are affected); the BPF program runs in the context of the
 * process that hit it, with its user registers (args in rdi, rsi on x86-64).
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_tracing.h>

char LICENSE[] SEC("license") = "GPL";

#include "ufunc.h"

#define MAXREC 8
struct call calls[MAXREC] = {};	/* .bss: read directly by the loader */
__u64 ncalls = 0, nret = 0;

struct {
	__uint(type, BPF_MAP_TYPE_HASH);
	__uint(max_entries, 1024);
	__type(key, u32);
	__type(value, struct call);
} inflight SEC(".maps");

SEC("uprobe")
int BPF_UPROBE(compute_entry, long a, long b)
{
	u32 tid = (u32)bpf_get_current_pid_tgid();
	struct call c = { .a = a, .b = b, .ns = bpf_ktime_get_ns() };

	bpf_map_update_elem(&inflight, &tid, &c, BPF_ANY);
	__sync_fetch_and_add(&ncalls, 1);
	return 0;
}

SEC("uretprobe")
int BPF_URETPROBE(compute_exit, long ret)
{
	u32 tid = (u32)bpf_get_current_pid_tgid();
	struct call *c = bpf_map_lookup_elem(&inflight, &tid);
	u64 i;

	if (!c)
		return 0;
	i = __sync_fetch_and_add(&nret, 1);
	if (i < MAXREC) {
		calls[i] = *c;
		calls[i].ret = ret;
		calls[i].ns = bpf_ktime_get_ns() - c->ns;
	}
	bpf_map_delete_elem(&inflight, &tid);
	return 0;
}
