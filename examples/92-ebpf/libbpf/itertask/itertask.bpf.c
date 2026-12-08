// SPDX-License-Identifier: GPL-2.0
/* itertask.bpf.c - BPF task iterator (5.8+): a "ps" written in BPF.
 * The program is called once per task (thread) by the seq_file machinery behind an
 * iterator fd (bpf_iter_create) or a file pinned in bpffs (bpftool iter pin);
 * BPF_SEQ_PRINTF writes into that seq_file. ctx->task == NULL marks the end.
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_tracing.h>
#include <bpf/bpf_core_read.h>

char LICENSE[] SEC("license") = "GPL";

SEC("iter/task")
int dump_task(struct bpf_iter__task *ctx)
{
	struct seq_file *seq = ctx->meta->seq;
	struct task_struct *t = ctx->task;

	if (!t)
		return 0;			/* end of iteration */
	if (ctx->meta->seq_num == 0)
		BPF_SEQ_PRINTF(seq, "%-7s %-7s %-6s %-5s %-10s %s\n",
			       "TGID", "PID", "STATE", "PRIO", "UTIME_MS", "COMM");
	if (t->pid != t->tgid)
		return 0;			/* thread-group leaders only */
	BPF_SEQ_PRINTF(seq, "%-7d %-7d %-6x %-5d %-10llu %s\n", t->tgid, t->pid,
		       t->__state, t->prio, t->utime / 1000000, t->comm);
	return 0;
}
