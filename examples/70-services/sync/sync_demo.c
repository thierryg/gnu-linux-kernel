// SPDX-License-Identifier: GPL-2.0
/*
 * sync_demo.c - one small, observable experiment per synchronization primitive:
 * bitops, atomic_t vs a racy plain counter, atomic64, refcount_t, spinlock
 * (bh/irqsave), rwlock, rw_semaphore, counting semaphore, seqlock, RCU list,
 * per-CPU counters, local_lock, and the 6.5 scope-based guards.
 * Everything runs at insmod time and reports to the kernel log.
 */
#include <linux/module.h>
#include <linux/kthread.h>
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/atomic.h>
#include <linux/refcount.h>
#include <linux/bitops.h>
#include <linux/bitmap.h>
#include <linux/spinlock.h>
#include <linux/rwlock.h>
#include <linux/rwsem.h>
#include <linux/semaphore.h>
#include <linux/mutex.h>
#include <linux/seqlock.h>
#include <linux/rculist.h>
#include <linux/slab.h>
#include <linux/percpu.h>
#include <linux/local_lock.h>
#include <linux/cleanup.h>
#include <linux/timer.h>
#include <linux/ktime.h>

#define NTHREADS 2

/*
 * Run fn(arg) in NTHREADS kthreads, one per CPU, started together, and wait
 * until each has called thread_done(). (Calling kthread_stop() on a thread
 * that has not run yet would cancel it before its function is even called.)
 */
static atomic_t thr_ready;
static DECLARE_COMPLETION(thr_done);

static void thread_start(void)
{
	atomic_inc(&thr_ready);
	while (atomic_read(&thr_ready) < NTHREADS)	/* start barrier */
		cpu_relax();
}

static int thread_done(void)
{
	complete(&thr_done);
	while (!kthread_should_stop())
		schedule_timeout_interruptible(1);
	return 0;
}

static void run_threads(int (*fn)(void *), void *arg, const char *name)
{
	struct task_struct *t[NTHREADS];
	int i, n = 0;

	atomic_set(&thr_ready, 0);
	reinit_completion(&thr_done);
	for (i = 0; i < NTHREADS; i++) {
		t[i] = kthread_create(fn, arg, "%s/%d", name, i);
		if (IS_ERR(t[i]))
			continue;
		get_task_struct(t[i]);	/* keep it valid after it exits */
		kthread_bind(t[i], i % num_online_cpus());
		wake_up_process(t[i]);
		n++;
	}
	if (n < NTHREADS)
		atomic_add(NTHREADS - n, &thr_ready);	/* do not block the others */
	while (n--)
		wait_for_completion(&thr_done);
	for (i = 0; i < NTHREADS; i++)
		if (!IS_ERR(t[i]))
			kthread_stop_put(t[i]);	/* waits for exit, drops our ref */
}

/* ---- 1. bit operations ------------------------------------------------- */
static void demo_bitops(void)
{
	DECLARE_BITMAP(map, 128);
	unsigned long word = 0;
	int old;

	bitmap_zero(map, 128);
	set_bit(3, map);
	set_bit(70, map);
	old = test_and_set_bit(3, map);	/* atomic RMW, returns old value */
	__set_bit(100, map);		/* non-atomic variant: caller locks */
	pr_info("sync: bitops: first=%lu next=%lu weight=%u test_and_set(3) old=%d\n",
		find_first_bit(map, 128), find_next_bit(map, 128, 4),
		bitmap_weight(map, 128), old);
	change_bit(0, &word);
	pr_info("sync: bitops: word=%#lx after change_bit(0)\n", word);
	old = test_and_clear_bit(0, &word);
	pr_info("sync: bitops: test_and_clear_bit(0)=%d, word=%#lx\n", old, word);
}

/* ---- 2. atomic_t versus a plain racy counter --------------------------- */
#define ATOMIC_LOOPS 1000000
static atomic_t acount = ATOMIC_INIT(0);
static int plain;	/* deliberately racy */

static int atomic_fn(void *arg)
{
	int i;

	thread_start();
	for (i = 0; i < ATOMIC_LOOPS; i++) {
		atomic_inc(&acount);
		/* READ_ONCE/WRITE_ONCE stop the compiler from merging the
		 * loop, but the load-add-store is still not atomic */
		WRITE_ONCE(plain, READ_ONCE(plain) + 1);
	}
	return thread_done();
}

static void demo_atomic(void)
{
	atomic64_t big = ATOMIC64_INIT(0);
	atomic_t v = ATOMIC_INIT(5);
	int old;

	run_threads(atomic_fn, NULL, "sync-atomic");
	pr_info("sync: atomic: expected %d, atomic_t=%d, plain int=%d "
		"(lost %d updates)\n",
		NTHREADS * ATOMIC_LOOPS, atomic_read(&acount), plain,
		NTHREADS * ATOMIC_LOOPS - plain);

	old = atomic_cmpxchg(&v, 5, 7);		/* returns the old value */
	pr_info("sync: atomic: cmpxchg(5->7) returned %d, v=%d\n",
		old, atomic_read(&v));
	old = atomic_fetch_add(3, &v);		/* returns the value before */
	pr_info("sync: atomic: fetch_add(3) returned %d, v=%d\n",
		old, atomic_read(&v));
	old = atomic_inc_return(&v);		/* returns the value after */
	pr_info("sync: atomic: inc_return() returned %d\n", old);
	pr_info("sync: atomic: dec_and_test() returned %d\n",
		atomic_dec_and_test(&v));
	atomic64_add(1ULL << 40, &big);
	pr_info("sync: atomic64: %lld\n", (long long)atomic64_read(&big));
}

/* ---- 3. refcount_t: an atomic_t that refuses to overflow or resurrect -- */
struct obj {
	refcount_t ref;
	int payload;
};

static void obj_put(struct obj *o)
{
	if (refcount_dec_and_test(&o->ref)) {
		pr_info("sync: refcount: last reference dropped, freeing\n");
		kfree(o);
	}
}

static void demo_refcount(void)
{
	struct obj *o = kzalloc(sizeof(*o), GFP_KERNEL);

	if (!o)
		return;
	refcount_set(&o->ref, 1);
	refcount_inc(&o->ref);		/* a second user */
	pr_info("sync: refcount: count=%u\n", refcount_read(&o->ref));
	if (refcount_inc_not_zero(&o->ref))	/* lookup-side pattern */
		pr_info("sync: refcount: inc_not_zero succeeded, count=%u\n",
			refcount_read(&o->ref));
	obj_put(o);
	obj_put(o);
	obj_put(o);
}

/* ---- 4. spinlock shared with a timer (softirq) and irqsave ------------- */
static DEFINE_SPINLOCK(stat_lock);
static unsigned long stat_events, stat_timer_hits;
static struct timer_list stat_timer;

static void stat_timer_fn(struct timer_list *t)
{
	/* softirq context: plain spin_lock is enough here because the
	 * process-context side disables BHs while it holds the lock */
	spin_lock(&stat_lock);
	stat_timer_hits++;
	stat_events++;
	spin_unlock(&stat_lock);
	if (stat_timer_hits < 20)
		mod_timer(t, jiffies + 1);
}

static void demo_spinlock(void)
{
	unsigned long flags;
	int i;

	timer_setup(&stat_timer, stat_timer_fn, 0);
	mod_timer(&stat_timer, jiffies + 1);
	for (i = 0; i < 1000; i++) {
		spin_lock_bh(&stat_lock);	/* blocks the timer softirq */
		stat_events++;
		spin_unlock_bh(&stat_lock);
		if (i % 100 == 0)
			msleep(2);
	}
	timer_delete_sync(&stat_timer);
	/* irqsave: correct whatever the caller's interrupt state */
	spin_lock_irqsave(&stat_lock, flags);
	pr_info("sync: spinlock: events=%lu (1000 process + %lu timer)\n",
		stat_events, stat_timer_hits);
	spin_unlock_irqrestore(&stat_lock, flags);
}

/* ---- 5. rwlock_t and rw_semaphore -------------------------------------- */
static DEFINE_RWLOCK(table_rwlock);
static DECLARE_RWSEM(cfg_rwsem);
static int table[4] = { 1, 2, 3, 4 };

static void demo_rw(void)
{
	int sum = 0, i;

	read_lock(&table_rwlock);		/* many readers in parallel */
	for (i = 0; i < 4; i++)
		sum += table[i];
	read_unlock(&table_rwlock);
	write_lock_bh(&table_rwlock);		/* one writer, no reader */
	table[0] = 10;
	write_unlock_bh(&table_rwlock);

	down_read(&cfg_rwsem);			/* sleeping reader lock */
	i = table[0];
	up_read(&cfg_rwsem);
	down_write(&cfg_rwsem);
	downgrade_write(&cfg_rwsem);		/* writer becomes a reader */
	up_read(&cfg_rwsem);
	pr_info("sync: rwlock: sum=%d, table[0] now %d\n", sum, i);
}

/* ---- 6. counting semaphore: at most 2 holders among 4 threads ----------- */
static struct semaphore slots;
static atomic_t inside = ATOMIC_INIT(0);
static atomic_t max_inside = ATOMIC_INIT(0);

static int sem_fn(void *arg)
{
	int k, n, m;

	thread_start();
	for (k = 0; k < 5; k++) {
		if (down_interruptible(&slots))
			break;
		n = atomic_inc_return(&inside);
		m = atomic_read(&max_inside);
		while (n > m && !atomic_try_cmpxchg(&max_inside, &m, n))
			;	/* m was reloaded by the failed cmpxchg */
		msleep(5);
		atomic_dec(&inside);
		up(&slots);
	}
	return thread_done();
}

static void demo_semaphore(void)
{
	sema_init(&slots, 2);		/* a counting semaphore of 2 tokens */
	run_threads(sem_fn, NULL, "sync-sem");
	run_threads(sem_fn, NULL, "sync-sem2");
	pr_info("sync: semaphore: max holders observed=%d (count 2)\n",
		atomic_read(&max_inside));
}

/* ---- 7. seqlock: lockless readers retry if a writer interfered ---------- */
static DEFINE_SEQLOCK(pos_lock);
static u64 pos_x, pos_y;	/* invariant: y == 2 * x */
static atomic_t seq_stop = ATOMIC_INIT(0);

static int seq_writer(void *arg)
{
	u64 i = 0;

	while (!atomic_read(&seq_stop)) {
		write_seqlock(&pos_lock);
		pos_x = ++i;
		pos_y = 2 * i;
		write_sequnlock(&pos_lock);
		cond_resched();
	}
	while (!kthread_should_stop())
		schedule_timeout_interruptible(1);
	return 0;
}

static void demo_seqlock(void)
{
	struct task_struct *w;
	unsigned long retries = 0, bad = 0, reads = 0;
	ktime_t end;
	unsigned int seq;
	u64 x, y;

	w = kthread_run_on_cpu(seq_writer, NULL, num_online_cpus() - 1,
			       "sync-seqw/%u");
	if (IS_ERR(w))
		return;
	end = ktime_add_ms(ktime_get(), 200);
	while (ktime_before(ktime_get(), end)) {
		do {
			seq = read_seqbegin(&pos_lock);
			x = pos_x;
			y = pos_y;
			retries++;
		} while (read_seqretry(&pos_lock, seq));
		retries--;
		reads++;
		if (y != 2 * x)
			bad++;
		if (!(reads & 1023))
			cond_resched();
	}
	atomic_set(&seq_stop, 1);
	kthread_stop(w);
	pr_info("sync: seqlock: %lu consistent reads, %lu retries, %lu torn\n",
		reads, retries, bad);
}

/* ---- 8. RCU-protected list: readers never block the updater ----------- */
struct cfg {
	struct list_head node;
	int key, value;
	struct rcu_head rcu;
};
static LIST_HEAD(cfg_list);
static DEFINE_MUTEX(cfg_mutex);		/* serializes updaters only */

static int cfg_lookup(int key)
{
	struct cfg *c;
	int v = -1;

	rcu_read_lock();
	list_for_each_entry_rcu(c, &cfg_list, node)
		if (c->key == key) {
			v = c->value;
			break;
		}
	rcu_read_unlock();
	return v;
}

static int cfg_update(int key, int value)
{
	struct cfg *old, *new;

	new = kmalloc(sizeof(*new), GFP_KERNEL);
	if (!new)
		return -ENOMEM;
	new->key = key;
	new->value = value;
	guard(mutex)(&cfg_mutex);	/* released at every return below */
	list_for_each_entry(old, &cfg_list, node)
		if (old->key == key) {
			list_replace_rcu(&old->node, &new->node);
			kfree_rcu(old, rcu);	/* freed after a grace period */
			return 0;
		}
	list_add_tail_rcu(&new->node, &cfg_list);
	return 0;
}

static void demo_rcu(void)
{
	struct cfg *c, *tmp;
	ktime_t t0;
	s64 us;

	cfg_update(1, 100);
	cfg_update(2, 200);
	cfg_update(1, 101);		/* replace: readers see 100 or 101 */
	t0 = ktime_get();
	synchronize_rcu();		/* waits for all pre-existing readers */
	us = ktime_us_delta(ktime_get(), t0);
	pr_info("sync: rcu: key1=%d key2=%d, synchronize_rcu() took %lld us\n",
		cfg_lookup(1), cfg_lookup(2), us);
	t0 = ktime_get();
	synchronize_rcu_expedited();
	pr_info("sync: rcu: synchronize_rcu_expedited() took %lld us\n",
		ktime_us_delta(ktime_get(), t0));
	scoped_guard(mutex, &cfg_mutex) {
		list_for_each_entry_safe(c, tmp, &cfg_list, node) {
			list_del_rcu(&c->node);
			kfree_rcu(c, rcu);
		}
	}
	rcu_barrier();	/* module unload: wait for queued kfree_rcu callbacks */
}

/* ---- 9. per-CPU data and local_lock ------------------------------------ */
static DEFINE_PER_CPU(unsigned long, pcpu_hits);
struct pcpu_stats {
	local_lock_t lock;
	u64 packets, bytes;	/* must be updated together */
};
static DEFINE_PER_CPU(struct pcpu_stats, pstats) = {
	.lock = INIT_LOCAL_LOCK(lock),
};

static int pcpu_fn(void *arg)
{
	struct pcpu_stats *s;
	unsigned long flags;
	int i;

	thread_start();
	for (i = 0; i < 100000; i++) {
		this_cpu_inc(pcpu_hits);	/* one preempt-safe instruction */
		/* local_lock: preempt_disable() on !RT, a per-CPU spinlock
		 * on PREEMPT_RT; lockdep knows about it in both cases */
		local_lock_irqsave(&pstats.lock, flags);
		s = this_cpu_ptr(&pstats);
		s->packets++;
		s->bytes += 64;
		local_unlock_irqrestore(&pstats.lock, flags);
	}
	return thread_done();
}

static void demo_percpu(void)
{
	unsigned long sum = 0;
	u64 pk = 0, by = 0;
	int cpu;

	run_threads(pcpu_fn, NULL, "sync-pcpu");
	for_each_possible_cpu(cpu) {
		sum += per_cpu(pcpu_hits, cpu);
		pk += per_cpu(pstats, cpu).packets;
		by += per_cpu(pstats, cpu).bytes;
		pr_info("sync: percpu: cpu%d hits=%lu\n", cpu, per_cpu(pcpu_hits, cpu));
	}
	pr_info("sync: percpu: total hits=%lu packets=%llu bytes=%llu\n",
		sum, pk, by);
}

/* ---- 10. guard()/scoped_guard() (6.5): unlock on every exit path ------- */
static DEFINE_MUTEX(dev_mutex);
static int dev_state;

static int set_state(int s)
{
	guard(mutex)(&dev_mutex);
	if (s < 0)
		return -EINVAL;		/* unlocked here ... */
	if (s == dev_state)
		return 0;		/* ... here ... */
	dev_state = s;
	return 1;			/* ... and here */
}

static void demo_guard(void)
{
	int a = set_state(3), b = set_state(3), c = set_state(-1);

	scoped_guard(spinlock_irqsave, &stat_lock)
		stat_events = 0;
	pr_info("sync: guard: results %d %d %d, mutex %s\n", a, b, c,
		mutex_is_locked(&dev_mutex) ? "LOCKED (bug)" : "unlocked");
}

static int __init sync_init(void)
{
	demo_bitops();
	demo_atomic();
	demo_refcount();
	demo_spinlock();
	demo_rw();
	demo_semaphore();
	demo_seqlock();
	demo_rcu();
	demo_percpu();
	demo_guard();
	return 0;
}

static void __exit sync_exit(void)
{
	pr_info("sync: unloaded\n");
}

module_init(sync_init);
module_exit(sync_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Synchronization primitives, one experiment each");
