// SPDX-License-Identifier: GPL-2.0
/* scx_mini.bpf.c - a minimal sched_ext scheduler: one global FIFO.
 *
 * sched_ext (6.12) lets a BPF struct_ops program implement a scheduling class
 * (SCHED_EXT, between the fair and idle classes). Tasks are queued in dispatch queues
 * (DSQs): every CPU has a local DSQ (SCX_DSQ_LOCAL) it runs tasks from, there is a
 * global one, and the scheduler can create its own (here SHARED_DSQ).
 *   select_cpu(): pick a CPU at wakeup; if it is idle, insert directly in its local DSQ.
 *   enqueue():    otherwise queue the task in our shared FIFO.
 *   dispatch():   a CPU has nothing to run: move the first task of SHARED_DSQ to it.
 * If the program misbehaves (stall, error), the kernel kills it and every task returns
 * to the fair class: a buggy BPF scheduler cannot hang the machine.
 * Based on the kernel's tools/sched_ext/scx_simple.bpf.c (FIFO mode only).
 */
#include <scx/common.bpf.h>

char _license[] SEC("license") = "GPL";

UEI_DEFINE(uei);		/* user exit info: why the scheduler was unloaded */

#define SHARED_DSQ 0

__u64 nr_local = 0, nr_queued = 0, nr_dispatched = 0;

/* stall = true: a deliberately broken scheduler that never dispatches the shared
 * queue. The sched_ext watchdog (ops.timeout_ms) must then eject it. */
const volatile bool stall = false;

s32 BPF_STRUCT_OPS(mini_select_cpu, struct task_struct *p, s32 prev_cpu, u64 wake_flags)
{
	bool is_idle = false;
	s32 cpu = scx_bpf_select_cpu_dfl(p, prev_cpu, wake_flags, &is_idle);

	if (is_idle) {
		__sync_fetch_and_add(&nr_local, 1);
		scx_bpf_dsq_insert(p, SCX_DSQ_LOCAL, SCX_SLICE_DFL, 0);
	}
	return cpu;
}

void BPF_STRUCT_OPS(mini_enqueue, struct task_struct *p, u64 enq_flags)
{
	__sync_fetch_and_add(&nr_queued, 1);
	scx_bpf_dsq_insert(p, SHARED_DSQ, SCX_SLICE_DFL, enq_flags);
}

void BPF_STRUCT_OPS(mini_dispatch, s32 cpu, struct task_struct *prev)
{
	if (stall)
		return;
	if (scx_bpf_dsq_move_to_local(SHARED_DSQ, 0))
		__sync_fetch_and_add(&nr_dispatched, 1);
}

s32 BPF_STRUCT_OPS_SLEEPABLE(mini_init)
{
	return scx_bpf_create_dsq(SHARED_DSQ, -1);	/* -1: any NUMA node */
}

void BPF_STRUCT_OPS(mini_exit, struct scx_exit_info *ei)
{
	UEI_RECORD(uei, ei);
}

SCX_OPS_DEFINE(mini_ops,
	       .select_cpu	= (void *)mini_select_cpu,
	       .enqueue		= (void *)mini_enqueue,
	       .dispatch	= (void *)mini_dispatch,
	       .init		= (void *)mini_init,
	       .exit		= (void *)mini_exit,
	       .name		= "mini");
