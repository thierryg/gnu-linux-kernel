// SPDX-License-Identifier: GPL-2.0
/*
 * deferred_demo.c - every way to defer work in 7.3, and the context each
 * one runs in: tasklet (deprecated), BH workqueue (6.9), system per-CPU and
 * unbound workqueues, private workqueues (unbound, ordered, high priority),
 * delayed work, disable_work(), irq_work; plus a concurrency experiment
 * showing what "concurrency managed" means.
 *
 *   insmod deferred_demo.ko [legacy_flags=1]
 * legacy_flags=1 allocates a workqueue with neither WQ_PERCPU nor WQ_UNBOUND,
 * which 7.3 reports with a one-time warning.
 */
#include <linux/module.h>
#include <linux/interrupt.h>
#include <linux/workqueue.h>
#include <linux/irq_work.h>
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/ktime.h>
#include <linux/sched.h>
#include <linux/preempt.h>

static bool legacy_flags;
module_param(legacy_flags, bool, 0444);
MODULE_PARM_DESC(legacy_flags, "allocate a workqueue without WQ_PERCPU/WQ_UNBOUND");

static void show_ctx(const char *who)
{
	const char *ctx = in_hardirq() ? "hardirq" :
			  in_serving_softirq() ? "softirq" :
			  in_task() ? "task" : "other";

	pr_info("deferred: %-22s ctx=%-7s cpu=%d comm=%-24s preempt_count=%#x\n",
		who, ctx, raw_smp_processor_id(), current->comm, preempt_count());
}

static DECLARE_COMPLETION(step);

/* 1. tasklet: softirq context, deprecated since BH workqueues (6.9) */
static void tasklet_fn(struct tasklet_struct *t)
{
	show_ctx("tasklet");
	complete(&step);
}
static DECLARE_TASKLET(demo_tasklet, tasklet_fn);

/* 2. BH workqueue: same softirq context, workqueue API */
static void bh_fn(struct work_struct *w)
{
	show_ctx("system_bh_wq work");
	complete(&step);
}
static DECLARE_WORK(bh_work, bh_fn);

/* 3. process-context work on the system workqueues */
static void percpu_fn(struct work_struct *w)
{
	show_ctx("system_percpu_wq work");
	complete(&step);
}
static DECLARE_WORK(percpu_work, percpu_fn);

static void dfl_fn(struct work_struct *w)
{
	show_ctx("system_dfl_wq work");
	complete(&step);
}
static DECLARE_WORK(dfl_work, dfl_fn);

/* 4. irq_work: runs in hard interrupt context (self-IPI "IWI" on x86) */
static void irqw_fn(struct irq_work *w)
{
	show_ctx("irq_work (hard)");
	complete(&step);
}
static struct irq_work demo_irqw = IRQ_WORK_INIT_HARD(irqw_fn);

/* 5. private workqueues */
static struct workqueue_struct *unbound_wq, *ordered_wq, *hipri_wq, *legacy_wq;

static void hipri_fn(struct work_struct *w)
{
	show_ctx("WQ_HIGHPRI work");
	complete(&step);
}
static DECLARE_WORK(hipri_work, hipri_fn);

/* 6. delayed work */
static ktime_t dw_queued;
static void dw_fn(struct work_struct *w)
{
	pr_info("deferred: delayed work ran %lld ms after queueing\n",
		ktime_ms_delta(ktime_get(), dw_queued));
	complete(&step);
}
static DECLARE_DELAYED_WORK(dwork, dw_fn);

static void never_fn(struct work_struct *w)
{
	pr_info("deferred: BUG: cancelled work ran\n");
}
static DECLARE_DELAYED_WORK(never_work, never_fn);

/* 7. concurrency: four items that each sleep 50 ms */
struct sleeper {
	struct work_struct work;
};
static struct sleeper sleepers[4];

static void sleeper_fn(struct work_struct *w)
{
	msleep(50);
}

static void concurrency(struct workqueue_struct *wq, const char *name, bool same_cpu)
{
	ktime_t t0 = ktime_get();
	int i;

	for (i = 0; i < ARRAY_SIZE(sleepers); i++) {
		INIT_WORK(&sleepers[i].work, sleeper_fn);
		if (same_cpu)
			queue_work_on(0, wq, &sleepers[i].work);
		else
			queue_work(wq, &sleepers[i].work);
	}
	flush_workqueue(wq);
	pr_info("deferred: 4 x msleep(50) on %-22s took %3lld ms\n", name,
		ktime_ms_delta(ktime_get(), t0));
}

static void wait_step(const char *what)
{
	if (!wait_for_completion_timeout(&step, HZ))
		pr_warn("deferred: %s did not run\n", what);
}

static int __init deferred_init(void)
{
	bool queued;

	show_ctx("module_init");

	tasklet_schedule(&demo_tasklet);
	wait_step("tasklet");
	queue_work(system_bh_wq, &bh_work);
	wait_step("bh work");
	schedule_work(&percpu_work);	/* == queue_work(system_percpu_wq) */
	wait_step("percpu work");
	queue_work(system_dfl_wq, &dfl_work);
	wait_step("dfl work");
	irq_work_queue(&demo_irqw);
	wait_step("irq_work");

	unbound_wq = alloc_workqueue("svc_unbound",
				     WQ_UNBOUND | WQ_MEM_RECLAIM | WQ_SYSFS, 0);
	ordered_wq = alloc_ordered_workqueue("svc_ordered", WQ_MEM_RECLAIM);
	hipri_wq = alloc_workqueue("svc_hipri", WQ_PERCPU | WQ_HIGHPRI, 0);
	if (!unbound_wq || !ordered_wq || !hipri_wq)
		goto fail;
	if (legacy_flags)
		legacy_wq = alloc_workqueue("svc_legacy", 0, 0);

	queue_work(hipri_wq, &hipri_work);
	wait_step("hipri work");

	dw_queued = ktime_get();
	queue_delayed_work(unbound_wq, &dwork, msecs_to_jiffies(500));
	mod_delayed_work(unbound_wq, &dwork, msecs_to_jiffies(20)); /* sooner */
	wait_step("delayed work");
	schedule_delayed_work(&never_work, HZ);
	pr_info("deferred: cancel_delayed_work_sync() returned %d (was pending)\n",
		cancel_delayed_work_sync(&never_work));

	disable_work_sync(&percpu_work);	/* 6.10: queueing now fails */
	queued = schedule_work(&percpu_work);
	pr_info("deferred: schedule_work() on a disabled work returned %d\n", queued);
	enable_and_queue_work(system_percpu_wq, &percpu_work);
	wait_step("re-enabled work");

	concurrency(ordered_wq, "ordered wq", false);
	concurrency(unbound_wq, "unbound wq", false);
	concurrency(system_percpu_wq, "per-CPU wq, CPU 0 only", true);
	return 0;
fail:
	if (unbound_wq)
		destroy_workqueue(unbound_wq);
	if (ordered_wq)
		destroy_workqueue(ordered_wq);
	if (hipri_wq)
		destroy_workqueue(hipri_wq);
	return -ENOMEM;
}

static void __exit deferred_exit(void)
{
	tasklet_kill(&demo_tasklet);
	cancel_work_sync(&bh_work);
	cancel_work_sync(&percpu_work);
	cancel_work_sync(&dfl_work);
	irq_work_sync(&demo_irqw);
	cancel_delayed_work_sync(&dwork);
	destroy_workqueue(unbound_wq);	/* drains it first */
	destroy_workqueue(ordered_wq);
	destroy_workqueue(hipri_wq);
	if (legacy_wq)
		destroy_workqueue(legacy_wq);
	pr_info("deferred: unloaded\n");
}

module_init(deferred_init);
module_exit(deferred_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Tasklets, BH workqueues, workqueues, delayed work, irq_work");
