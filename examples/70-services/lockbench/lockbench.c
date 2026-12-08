// SPDX-License-Identifier: GPL-2.0
/*
 * lockbench.c - N kthreads hammer one shared counter with different
 * protections and report the cost per operation.
 *
 *   insmod lockbench.ko threads=2 iters=200000
 *
 * Modes: per-CPU counter (no sharing), atomic_inc, cmpxchg loop, spinlock,
 * arch spinlock (the bare qspinlock, invisible to lockdep), mutex.
 * Threads are bound round-robin to the online CPUs and start together.
 */
#include <linux/module.h>
#include <linux/kthread.h>
#include <linux/spinlock.h>
#include <linux/mutex.h>
#include <linux/atomic.h>
#include <linux/percpu.h>
#include <linux/ktime.h>
#include <linux/slab.h>
#include <linux/delay.h>
#include <linux/math64.h>

static int threads = 2;
module_param(threads, int, 0444);
MODULE_PARM_DESC(threads, "number of competing kthreads (1-16)");
static int iters = 200000;
module_param(iters, int, 0444);
MODULE_PARM_DESC(iters, "increments per thread");

enum mode { M_PERCPU, M_ATOMIC, M_CMPXCHG, M_SPIN, M_ARCHSPIN, M_MUTEX, M_NR };
static const char * const mode_name[M_NR] = {
	"percpu", "atomic", "cmpxchg", "spinlock", "arch_spin", "mutex",
};

static DEFINE_PER_CPU(unsigned long, pcount);
static atomic_long_t acount;
static unsigned long counter;		/* protected by the lock under test */
static DEFINE_SPINLOCK(slock);
static arch_spinlock_t alock = __ARCH_SPIN_LOCK_UNLOCKED;
static DEFINE_MUTEX(mlock);

static enum mode cur_mode;
static atomic_t ready, finished;
static bool go;
static DECLARE_WAIT_QUEUE_HEAD(done_wq);

static int bench_fn(void *arg)
{
	long old;
	int i;

	atomic_inc(&ready);
	while (!READ_ONCE(go))		/* start barrier */
		cpu_relax();

	for (i = 0; i < iters; i++) {
		switch (cur_mode) {
		case M_PERCPU:
			this_cpu_inc(pcount);
			break;
		case M_ATOMIC:
			atomic_long_inc(&acount);
			break;
		case M_CMPXCHG:
			old = atomic_long_read(&acount);
			while (!atomic_long_try_cmpxchg(&acount, &old, old + 1))
				;
			break;
		case M_SPIN:
			spin_lock(&slock);
			counter++;
			spin_unlock(&slock);
			break;
		case M_ARCHSPIN:
			preempt_disable();	/* spin_lock() does this for us */
			arch_spin_lock(&alock);
			counter++;
			arch_spin_unlock(&alock);
			preempt_enable();
			break;
		case M_MUTEX:
			mutex_lock(&mlock);
			counter++;
			mutex_unlock(&mlock);
			break;
		default:
			break;
		}
	}
	atomic_inc(&finished);
	wake_up(&done_wq);
	while (!kthread_should_stop())
		schedule_timeout_interruptible(1);
	return 0;
}

static unsigned long total_count(void)
{
	unsigned long sum = 0;
	int cpu;

	switch (cur_mode) {
	case M_PERCPU:
		for_each_possible_cpu(cpu)
			sum += per_cpu(pcount, cpu);
		return sum;
	case M_ATOMIC:
	case M_CMPXCHG:
		return atomic_long_read(&acount);
	default:
		return counter;
	}
}

static int run_mode(enum mode m)
{
	struct task_struct **t;
	u64 elapsed, ops = (u64)threads * iters, ns_x10, mops_x100;
	unsigned long got;
	ktime_t t0;
	int i, cpu;

	t = kcalloc(threads, sizeof(*t), GFP_KERNEL);
	if (!t)
		return -ENOMEM;
	cur_mode = m;
	counter = 0;
	atomic_long_set(&acount, 0);
	for_each_possible_cpu(cpu)
		per_cpu(pcount, cpu) = 0;
	atomic_set(&ready, 0);
	atomic_set(&finished, 0);
	WRITE_ONCE(go, false);

	for (i = 0; i < threads; i++) {
		t[i] = kthread_create(bench_fn, NULL, "lockbench/%d", i);
		if (IS_ERR(t[i])) {
			t[i] = NULL;
			continue;
		}
		get_task_struct(t[i]);
		kthread_bind(t[i], i % num_online_cpus());
		wake_up_process(t[i]);
	}
	while (atomic_read(&ready) < threads)
		msleep(1);
	t0 = ktime_get();
	WRITE_ONCE(go, true);
	wait_event(done_wq, atomic_read(&finished) == threads);
	elapsed = ktime_to_ns(ktime_sub(ktime_get(), t0));
	for (i = 0; i < threads; i++)
		if (t[i])
			kthread_stop_put(t[i]);
	kfree(t);

	got = total_count();
	/* wall-clock ns per increment, and aggregate million increments/s */
	ns_x10 = div64_u64(elapsed * 10, ops);
	mops_x100 = div64_u64(ops * 100000, elapsed);
	pr_info("lockbench: threads=%d mode=%-9s %4llu.%llu ns/op "
		"%5llu.%02llu Mops/s %s\n",
		threads, mode_name[m], ns_x10 / 10, ns_x10 % 10,
		mops_x100 / 100, mops_x100 % 100,
		got == ops ? "count-ok" : "COUNT-WRONG");
	return 0;
}

static int __init lockbench_init(void)
{
	int m;

	if (threads < 1 || threads > 16 || iters < 1)
		return -EINVAL;
	for (m = 0; m < M_NR; m++)
		run_mode(m);
	return 0;
}

static void __exit lockbench_exit(void)
{
}

module_init(lockbench_init);
module_exit(lockbench_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Contention benchmark: atomic vs spinlock vs mutex");
