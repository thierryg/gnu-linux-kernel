// SPDX-License-Identifier: GPL-2.0
/* vfslat.bpf.c - latency histogram of vfs_read() with fentry/fexit
 * (BPF trampoline, 5.5+).
 * fentry sees the arguments, fexit sees the arguments AND the return value: no
 * kretprobe-style per-call bookkeeping of the arguments is needed. The start time is
 * still kept per thread in a hash map (keyed by tid) to compute the latency.
 * Buckets: log2(ns). Only calls returning > 0 bytes are counted in "bytes".
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_tracing.h>

char LICENSE[] SEC("license") = "GPL";

#define NSLOTS 32
const volatile char target_comm[16] = {};	/* empty: all processes */

struct {
	__uint(type, BPF_MAP_TYPE_HASH);
	__uint(max_entries, 10240);
	__type(key, u32);			/* tid */
	__type(value, u64);			/* entry timestamp */
} start SEC(".maps");

struct {
	__uint(type, BPF_MAP_TYPE_PERCPU_ARRAY);	/* no atomics needed: one copy per CPU */
	__uint(max_entries, NSLOTS);
	__type(key, u32);
	__type(value, u64);
} hist SEC(".maps");

/* global: lives in the .bss map (use __u64: the skeleton sees it) */
__u64 total_bytes = 0;

static __always_inline bool comm_ok(void)
{
	char c[16];
	int i;

	if (!target_comm[0])
		return true;
	bpf_get_current_comm(c, sizeof(c));
	for (i = 0; i < 16; i++) {		/* bounded loop: fine since 5.3 */
		if (c[i] != target_comm[i])
			return false;
		if (!c[i])
			break;
	}
	return true;
}

static __always_inline u32 log2l(u64 v)
{
	u32 r = 0;

	while (v > 1 && r < NSLOTS - 1) {
		v >>= 1;
		r++;
	}
	return r;
}

SEC("fentry/vfs_read")
int BPF_PROG(vfs_read_entry, struct file *file, char *buf, size_t count, loff_t *pos)
{
	u32 tid = (u32)bpf_get_current_pid_tgid();
	u64 ts = bpf_ktime_get_ns();

	if (!comm_ok())
		return 0;
	bpf_map_update_elem(&start, &tid, &ts, BPF_ANY);
	return 0;
}

SEC("fexit/vfs_read")
int BPF_PROG(vfs_read_exit, struct file *file, char *buf, size_t count, loff_t *pos,
	     ssize_t ret)
{
	u32 tid = (u32)bpf_get_current_pid_tgid();
	u64 *tsp, *slot;
	u32 idx;

	tsp = bpf_map_lookup_elem(&start, &tid);
	if (!tsp)
		return 0;
	idx = log2l(bpf_ktime_get_ns() - *tsp);
	bpf_map_delete_elem(&start, &tid);
	slot = bpf_map_lookup_elem(&hist, &idx);
	if (slot)
		(*slot)++;
	if (ret > 0)
		__sync_fetch_and_add(&total_bytes, ret);
	return 0;
}
