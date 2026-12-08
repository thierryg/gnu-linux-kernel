// SPDX-License-Identifier: GPL-2.0
/*
 * kthread_demo.c - the kernel thread API of 7.3, from the KDT2010 "thd" example
 * (slide 283) to parking, the freezer, completions, per-CPU threads and the
 * kthread_worker.
 *
 *   insmod kthread_demo.ko             start everything, see dmesg and ps
 *   echo 1 > /sys/module/kthread_demo/parameters/park    park the main thread
 *   echo 0 > /sys/module/kthread_demo/parameters/park    unpark it
 *   rmmod kthread_demo                 kthread_stop() everything
 */
#include <linux/module.h>
#include <linux/kthread.h>
#include <linux/completion.h>
#include <linux/freezer.h>
#include <linux/sched.h>
#include <linux/delay.h>
#include <linux/percpu.h>
#include <linux/slab.h>
#include <linux/cpumask.h>

/* 1. The slide 283 thread, modernized: a loop that polls kthread_should_stop() */
static struct task_struct *main_thread;
static unsigned long main_loops;

static int main_fn(void *data)
{
	set_freezable();	/* kthreads are not freezable by default */
	pr_info("kdemo: main thread pid %d on CPU %d, freezable\n",
		current->pid, raw_smp_processor_id());
	while (!kthread_should_stop()) {
		if (kthread_should_park()) {
			pr_info("kdemo: parking after %lu loops\n", main_loops);
			kthread_parkme();	/* sleeps in TASK_PARKED */
			pr_info("kdemo: unparked\n");
			continue;
		}
		if (try_to_freeze())	/* true when we were frozen and thawed */
			pr_info("kdemo: thawed after suspend/freeze\n");
		schedule_timeout_interruptible(msecs_to_jiffies(100));
		main_loops++;
	}
	pr_info("kdemo: main thread stops after %lu loops\n", main_loops);
	return 0;	/* becomes kthread_stop()'s return value */
}

/* "park" module parameter: park/unpark the main thread from user space */
static bool parked;
static int park_set(const char *val, const struct kernel_param *kp)
{
	bool want;
	int ret = kstrtobool(val, &want);

	if (ret)
		return ret;
	if (!main_thread || want == parked)
		return 0;
	if (want)
		ret = kthread_park(main_thread);	/* waits until it is parked */
	else
		kthread_unpark(main_thread);
	if (!ret)
		parked = want;
	return ret;
}

static const struct kernel_param_ops park_ops = {
	.set = park_set,
	.get = param_get_bool,
};
module_param_cb(park, &park_ops, &parked, 0644);
MODULE_PARM_DESC(park, "1 parks the main kthread, 0 unparks it");

/* 2. A one-shot thread: kthread_create() + wake_up_process() + completion */
static DECLARE_COMPLETION(oneshot_done);
static unsigned long oneshot_result;

static int oneshot_fn(void *data)
{
	unsigned long n = (unsigned long)data, sum = 0, i;

	for (i = 1; i <= n; i++)
		sum += i;
	oneshot_result = sum;
	/* complete() and do_exit() in one call: the module text may go away
	 * as soon as the waiter returns, so we must not execute one more
	 * instruction of this module after complete(). 5.17 renamed
	 * complete_and_exit() to kthread_complete_and_exit(). */
	kthread_complete_and_exit(&oneshot_done, 0);
}

/* 3. One thread bound to each online CPU */
static DEFINE_PER_CPU(struct task_struct *, pcpu_thread);
static DEFINE_PER_CPU(unsigned long, pcpu_loops);

static int pcpu_fn(void *data)
{
	while (!kthread_should_stop()) {
		/* bound with kthread_bind(): this CPU never changes */
		this_cpu_inc(pcpu_loops);
		schedule_timeout_interruptible(HZ / 4);
	}
	return 0;
}

/* 4. A kthread_worker: a dedicated thread that runs queued work items */
static struct kthread_worker *worker;
struct demo_job {
	struct kthread_work work;
	int id;
};
static struct demo_job jobs[3];

static void job_fn(struct kthread_work *work)
{
	struct demo_job *job = container_of(work, struct demo_job, work);

	pr_info("kdemo: worker job %d runs in %s (pid %d)\n",
		job->id, current->comm, current->pid);
}

static int __init kdemo_init(void)
{
	struct task_struct *t;
	unsigned long left;
	unsigned int cpu;
	int i;

	main_thread = kthread_run(main_fn, NULL, "kdemo-main");
	if (IS_ERR(main_thread))
		return PTR_ERR(main_thread);

	/* created stopped: we could set its priority or affinity here */
	t = kthread_create(oneshot_fn, (void *)1000000UL, "kdemo-oneshot");
	if (IS_ERR(t)) {
		kthread_stop(main_thread);
		return PTR_ERR(t);
	}
	wake_up_process(t);
	left = wait_for_completion_timeout(&oneshot_done, HZ);
	if (!left)
		pr_warn("kdemo: one-shot thread timed out\n");
	else
		pr_info("kdemo: one-shot sum=%lu, %u ms of the 1000 ms timeout left\n",
			oneshot_result, jiffies_to_msecs(left));

	for_each_online_cpu(cpu) {
		t = kthread_run_on_cpu(pcpu_fn, NULL, cpu, "kdemo/%u");
		if (IS_ERR(t))
			t = NULL;
		per_cpu(pcpu_thread, cpu) = t;
	}

	worker = kthread_run_worker(0, "kdemo-worker");
	if (IS_ERR(worker)) {
		worker = NULL;
	} else {
		for (i = 0; i < ARRAY_SIZE(jobs); i++) {
			jobs[i].id = i;
			kthread_init_work(&jobs[i].work, job_fn);
			kthread_queue_work(worker, &jobs[i].work);
		}
		kthread_flush_worker(worker);	/* wait until all three ran */
	}
	pr_info("kdemo: loaded\n");
	return 0;
}

static void __exit kdemo_exit(void)
{
	unsigned int cpu;
	int ret;

	if (worker)
		kthread_destroy_worker(worker);
	for_each_possible_cpu(cpu) {
		struct task_struct *t = per_cpu(pcpu_thread, cpu);

		if (t) {
			kthread_stop(t);
			pr_info("kdemo: kdemo/%u looped %lu times\n",
				cpu, per_cpu(pcpu_loops, cpu));
		}
	}
	/* kthread_stop() on a parked thread unparks it first */
	ret = kthread_stop(main_thread);
	pr_info("kdemo: unloaded, main thread returned %d\n", ret);
}

module_init(kdemo_init);
module_exit(kdemo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Kernel threads: kthread_run, park, freezer, completion, worker");
