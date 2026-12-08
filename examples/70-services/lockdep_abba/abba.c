// SPDX-License-Identifier: GPL-2.0
/*
 * abba.c - a classic AB-BA lock inversion that lockdep (CONFIG_PROVE_LOCKING)
 * reports although it never actually deadlocks during the test: lockdep
 * proves the *possibility* from the order in which locks were ever taken.
 *
 * "configure" takes cfg_lock then stats_lock; "report", in another thread,
 * takes stats_lock then cfg_lock. Run them one after the other: no hang, but
 * the dependency graph now holds a cycle and lockdep prints the splat.
 */
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/kthread.h>
#include <linux/completion.h>

static DEFINE_MUTEX(cfg_lock);
static DEFINE_MUTEX(stats_lock);
static int cfg_value, stats_reads;

static void configure(int v)		/* order: cfg_lock -> stats_lock */
{
	mutex_lock(&cfg_lock);
	cfg_value = v;
	mutex_lock(&stats_lock);
	stats_reads = 0;
	mutex_unlock(&stats_lock);
	mutex_unlock(&cfg_lock);
}

static int report(void)			/* order: stats_lock -> cfg_lock (BUG) */
{
	int v;

	mutex_lock(&stats_lock);
	stats_reads++;
	mutex_lock(&cfg_lock);
	v = cfg_value;
	mutex_unlock(&cfg_lock);
	mutex_unlock(&stats_lock);
	return v;
}

static DECLARE_COMPLETION(reporter_done);

static int reporter_fn(void *arg)
{
	pr_info("abba: reporter thread reads %d\n", report());
	kthread_complete_and_exit(&reporter_done, 0);
}

static int __init abba_init(void)
{
	struct task_struct *t;

	configure(42);
	t = kthread_run(reporter_fn, NULL, "abba-reporter");
	if (IS_ERR(t))
		return PTR_ERR(t);
	wait_for_completion(&reporter_done);
	pr_info("abba: done, no real deadlock happened this time\n");
	return 0;
}

static void __exit abba_exit(void)
{
}

module_init(abba_init);
module_exit(abba_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("AB-BA mutex inversion detected by lockdep");
