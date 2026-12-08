// SPDX-License-Identifier: GPL-2.0
/* execsnoop.bpf.c - report every successful exec() through a BPF ring buffer.
 * Attach point: tp_btf/sched_process_exec (BTF-typed raw tracepoint, 5.5+):
 * the arguments are real kernel pointers (struct task_struct *, struct linux_binprm *),
 * readable directly thanks to BTF, without bpf_probe_read_kernel().
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_tracing.h>
#include <bpf/bpf_core_read.h>
#include "execsnoop.h"

char LICENSE[] SEC("license") = "GPL";

struct {
	__uint(type, BPF_MAP_TYPE_RINGBUF);
	__uint(max_entries, 256 * 1024);	/* bytes, power of 2 and page multiple */
} events SEC(".maps");

/* set by user space before load (read-only after load: .rodata) */
const volatile int target_ppid = 0;

SEC("tp_btf/sched_process_exec")
int BPF_PROG(handle_exec, struct task_struct *p, pid_t old_pid, struct linux_binprm *bprm)
{
	struct event *e;
	int ppid = BPF_CORE_READ(p, real_parent, tgid);

	if (target_ppid && ppid != target_ppid)
		return 0;
	e = bpf_ringbuf_reserve(&events, sizeof(*e), 0);
	if (!e)
		return 0;	/* ring full: event lost (user space too slow) */
	e->pid = p->tgid;
	e->ppid = ppid;
	e->uid = (unsigned int)bpf_get_current_uid_gid();
	e->ts_ns = bpf_ktime_get_ns();
	bpf_get_current_comm(e->comm, sizeof(e->comm));
	bpf_probe_read_kernel_str(e->filename, sizeof(e->filename), bprm->filename);
	bpf_ringbuf_submit(e, 0);
	return 0;
}
