// SPDX-License-Identifier: GPL-2.0
/*
 * timer_demo.c - time in the kernel, 7.3 style.
 *
 *  1. jiffies, HZ, jiffies_64, time_after() across a wrap, the ktime clocks;
 *  2. the KDT2010 slide 303 periodic timer, ported to timer_setup(),
 *     timer_container_of() (6.16) and timer_delete_sync() (6.2, del_timer
 *     removed in 6.15);
 *  3. measured lateness of a 1-jiffy timer_list, of a 100 us hrtimer
 *     (hrtimer_setup(), 6.15) in soft and hard mode, and of the delay/sleep
 *     helpers (udelay, usleep_range, fsleep, msleep, schedule_timeout).
 */
#include <linux/module.h>
#include <linux/jiffies.h>
#include <linux/timer.h>
#include <linux/hrtimer.h>
#include <linux/ktime.h>
#include <linux/timekeeping.h>
#include <linux/delay.h>
#include <linux/completion.h>
#include <linux/sort.h>
#include <linux/slab.h>
#include <linux/sched/clock.h>

static int ticks = 3;
module_param(ticks, int, 0444);
MODULE_PARM_DESC(ticks, "periods of the slide-303 periodic timer");
static int samples = 500;
module_param(samples, int, 0444);
MODULE_PARM_DESC(samples, "samples per jitter measurement");

/* ---- statistics on an array of lateness values (ns) --------------------- */
static int cmp_s64(const void *a, const void *b)
{
	s64 x = *(const s64 *)a, y = *(const s64 *)b;

	return x < y ? -1 : x > y;
}

static void report(const char *what, s64 *v, int n)
{
	s64 sum = 0;
	int i;

	sort(v, n, sizeof(*v), cmp_s64, NULL);
	for (i = 0; i < n; i++)
		sum += v[i];
	pr_info("timers: %-28s n=%4d min=%7lld avg=%7lld p99=%7lld max=%7lld ns late\n",
		what, n, v[0], div_s64(sum, n), v[n * 99 / 100], v[n - 1]);
}

/* ---- 1. clocks ---------------------------------------------------------- */
static void show_clocks(void)
{
	unsigned long a = ULONG_MAX - 5, b = a + 10;	/* b wrapped around */
	struct timespec64 ts;

	pr_info("timers: HZ=%d jiffies=%lu jiffies_64=%llu (INITIAL_JIFFIES=%lu)\n",
		HZ, jiffies, get_jiffies_64(), (unsigned long)INITIAL_JIFFIES);
	pr_info("timers: uptime from jiffies: %u ms\n",
		jiffies_to_msecs(jiffies - INITIAL_JIFFIES));
	pr_info("timers: wrap: b > a is %d, time_after(b, a) is %d\n",
		b > a, time_after(b, a));
	pr_info("timers: 1 jiffy = %u us, msecs_to_jiffies(10)=%lu, "
		"secs_to_jiffies(2)=%lu\n",
		jiffies_to_usecs(1), msecs_to_jiffies(10), secs_to_jiffies(2));
	ktime_get_real_ts64(&ts);
	pr_info("timers: ktime_get=%lld ns, boottime=%lld ns, real=%lld.%09ld s\n",
		ktime_get_ns(), ktime_get_boottime_ns(),
		(long long)ts.tv_sec, ts.tv_nsec);
	pr_info("timers: coarse=%lld ns, raw=%lld ns, local_clock=%llu ns\n",
		ktime_get_coarse_ns(), ktime_get_raw_ns(), local_clock());
}

/* ---- 2. KDT2010 slide 303, modernized ----------------------------------- */
struct periodic {
	struct timer_list timer;
	int count;
	struct completion done;
};
static struct periodic per;

static void periodic_fn(struct timer_list *t)
{
	/* the callback gets the timer; recover the enclosing structure */
	struct periodic *p = timer_container_of(p, t, timer);
	struct timespec64 now;

	ktime_get_real_ts64(&now);	/* replaces do_gettimeofday() */
	pr_info("timers: periodic #%d time_of_day: %lld.%06ld\n", p->count,
		(long long)now.tv_sec, now.tv_nsec / NSEC_PER_USEC);
	if (++p->count < ticks)
		mod_timer(&p->timer, jiffies + HZ);	/* re-arm: periodic */
	else
		complete(&p->done);
}

/* ---- 3a. timer_list lateness ------------------------------------------- */
struct tl_meas {
	struct timer_list timer;
	ktime_t expected;
	s64 *v;
	int n;
	struct completion done;
};

static void tl_fn(struct timer_list *t)
{
	struct tl_meas *m = timer_container_of(m, t, timer);

	m->v[m->n++] = ktime_to_ns(ktime_sub(ktime_get(), m->expected));
	if (m->n < samples) {
		/* expires on the next tick; that tick is up to 1 jiffy away */
		m->expected = ktime_add_ns(ktime_get(), TICK_NSEC);
		mod_timer(&m->timer, jiffies + 1);
	} else {
		complete(&m->done);
	}
}

/* ---- 3b. hrtimer lateness ---------------------------------------------- */
#define HR_PERIOD_NS (100 * NSEC_PER_USEC)
struct hr_meas {
	struct hrtimer timer;
	s64 *v;
	int n;
	struct completion done;
};

static enum hrtimer_restart hr_fn(struct hrtimer *t)
{
	struct hr_meas *m = container_of(t, struct hr_meas, timer);

	/* lateness against the programmed expiry of this very period */
	m->v[m->n++] = ktime_to_ns(ktime_sub(ktime_get(), hrtimer_get_expires(t)));
	if (m->n >= samples) {
		complete(&m->done);
		return HRTIMER_NORESTART;
	}
	/* next expiry = previous expiry + period: no cumulative drift */
	hrtimer_forward_now(t, ns_to_ktime(HR_PERIOD_NS));
	return HRTIMER_RESTART;
}

static void measure_hrtimer(s64 *v, enum hrtimer_mode mode, const char *what)
{
	static struct hr_meas m;

	m.v = v;
	m.n = 0;
	init_completion(&m.done);
	hrtimer_setup(&m.timer, hr_fn, CLOCK_MONOTONIC, mode);
	hrtimer_start(&m.timer, ns_to_ktime(HR_PERIOD_NS), mode);
	wait_for_completion(&m.done);
	hrtimer_cancel(&m.timer);
	report(what, v, m.n);
}

/* ---- 3c. delays and sleeps (process context) --------------------------- */
#define MEASURE(label, nominal_ns, stmt) do {				\
	int i_;								\
	for (i_ = 0; i_ < n; i_++) {					\
		ktime_t t0_ = ktime_get();				\
		stmt;							\
		v[i_] = ktime_to_ns(ktime_sub(ktime_get(), t0_)) - (nominal_ns); \
	}								\
	report(label, v, n);						\
} while (0)

static void measure_delays(s64 *v)
{
	int n = min(samples, 200);

	MEASURE("udelay(10) [busy]", 10000, udelay(10));
	MEASURE("ndelay(500) [busy]", 500, ndelay(500));
	MEASURE("usleep_range(100,200)", 100000, usleep_range(100, 200));
	MEASURE("fsleep(50)", 50000, fsleep(50));
	MEASURE("msleep(1)", 1000000, msleep(1));
	MEASURE("schedule_timeout(1 jiffy)", 1000000,
		schedule_timeout_uninterruptible(1));
}

static int __init timer_demo_init(void)
{
	static struct tl_meas tl;
	s64 *v;

	if (samples < 10 || samples > 100000)
		return -EINVAL;
	v = kvmalloc_array(samples, sizeof(*v), GFP_KERNEL);
	if (!v)
		return -ENOMEM;

	show_clocks();

	init_completion(&per.done);
	timer_setup(&per.timer, periodic_fn, 0);
	mod_timer(&per.timer, jiffies + HZ);
	wait_for_completion(&per.done);
	timer_delete_sync(&per.timer);	/* was del_timer_sync() */

	tl.v = v;
	tl.n = 0;
	init_completion(&tl.done);
	timer_setup(&tl.timer, tl_fn, 0);
	tl.expected = ktime_add_ns(ktime_get(), TICK_NSEC);
	mod_timer(&tl.timer, jiffies + 1);
	wait_for_completion(&tl.done);
	timer_shutdown_sync(&tl.timer);	/* 6.2: cannot be re-armed after this */
	report("timer_list +1 jiffy", v, tl.n);

	measure_hrtimer(v, HRTIMER_MODE_REL_SOFT, "hrtimer 100us REL_SOFT");
	measure_hrtimer(v, HRTIMER_MODE_REL_HARD, "hrtimer 100us REL_HARD");
	measure_delays(v);
	kvfree(v);
	return 0;
}

static void __exit timer_demo_exit(void)
{
}

module_init(timer_demo_init);
module_exit(timer_demo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("jiffies, timer_list, hrtimer and delay jitter");
