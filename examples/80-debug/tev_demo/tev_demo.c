// SPDX-License-Identifier: GPL-2.0
/*
 * tev_demo.c - a kthread that fires the custom trace event tev_demo:tev_tick
 * every 50 ms, plus a trace_printk() every 10 ticks (debug-only: it prints
 * a big warning banner at load time and must never be in shipped code).
 */
#include <linux/module.h>
#include <linux/kthread.h>
#include <linux/delay.h>
#include <linux/ktime.h>

#define CREATE_TRACE_POINTS
#include "tev_demo_trace.h"

static bool use_trace_printk;
module_param(use_trace_printk, bool, 0444);

static struct task_struct *worker;

static noinline u64 tev_work(unsigned int seq)
{
	u64 t0 = ktime_get_ns();
	unsigned int i, acc = 0;

	for (i = 0; i < 1000 * (seq % 4 + 1); i++)
		acc += i ^ seq;
	barrier_data(&acc);
	return ktime_get_ns() - t0;
}

static int tev_thread(void *unused)
{
	unsigned int seq = 0;

	while (!kthread_should_stop()) {
		u64 ns = tev_work(seq);

		/* a static key: costs a NOP when the event is disabled */
		trace_tev_tick(seq, seq & 1 ? "odd" : "even", ns);
		if (use_trace_printk && seq % 10 == 0)
			trace_printk("tev_demo: trace_printk at seq %u\n", seq);
		seq++;
		msleep(50);
	}
	return 0;
}

static int __init tev_demo_init(void)
{
	worker = kthread_run(tev_thread, NULL, "tev_demo");
	return PTR_ERR_OR_ZERO(worker);
}

static void __exit tev_demo_exit(void)
{
	kthread_stop(worker);
}

module_init(tev_demo_init);
module_exit(tev_demo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("custom TRACE_EVENT and trace_printk demo");
