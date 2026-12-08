// SPDX-License-Identifier: BSD-3-Clause
/*
 * sched_demo.c - scheduling policies seen from user space (Part IV).
 *  1. priority ranges of every policy;
 *  2. nice -> weight: two CPU hogs pinned on CPU 0, CPU time shares;
 *  3. SCHED_FIFO / SCHED_RR / SCHED_BATCH / SCHED_IDLE switches;
 *  4. SCHED_DEADLINE: runtime 2 ms every 10 ms -> about 20% of a CPU,
 *     and sched_getattr(SCHED_GETATTR_FLAG_DL_DYNAMIC) (7.1+).
 * Must run as root (real-time and deadline policies).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef SCHED_DEADLINE
#define SCHED_DEADLINE 6
#endif
#ifndef SCHED_EXT
#define SCHED_EXT 7
#endif
#define DL_DYNAMIC 0x01		/* SCHED_GETATTR_FLAG_DL_DYNAMIC (7.1) */

/* Same layout as struct sched_attr (include/uapi/linux/sched/types.h) */
struct dl_attr {
	uint32_t size, sched_policy;
	uint64_t sched_flags;
	int32_t sched_nice;
	uint32_t sched_priority;
	uint64_t sched_runtime, sched_deadline, sched_period;
	uint32_t sched_util_min, sched_util_max;
};

/* the DL_DYNAMIC absolute deadline is in ktime_get_ns() = CLOCK_MONOTONIC */
static int64_t mono_ns(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static double cpu_seconds(pid_t pid)
{
	char path[64], line[1024], *p;
	unsigned long ut = 0, st = 0;
	FILE *f;

	snprintf(path, sizeof(path), "/proc/%d/stat", pid);
	f = fopen(path, "r");
	if (!f || !fgets(line, sizeof(line), f)) {
		if (f)
			fclose(f);
		return -1;
	}
	fclose(f);
	p = strrchr(line, ')') + 2;	/* field 3 */
	sscanf(p, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %lu %lu",
	       &ut, &st);
	return (double)(ut + st) / sysconf(_SC_CLK_TCK);
}

static pid_t hog(int nice_val, int cpu)
{
	pid_t pid = fork();

	if (pid == 0) {
		cpu_set_t set;

		CPU_ZERO(&set);
		CPU_SET(cpu, &set);
		sched_setaffinity(0, sizeof(set), &set);
		setpriority(PRIO_PROCESS, 0, nice_val);
		for (;;)
			;
	}
	return pid;
}

static void nice_pair(int n1, int n2)
{
	pid_t a = hog(n1, 0), b = hog(n2, 0);
	double ca, cb;

	sleep(3);
	ca = cpu_seconds(a);
	cb = cpu_seconds(b);
	kill(a, SIGKILL);
	kill(b, SIGKILL);
	waitpid(a, NULL, 0);
	waitpid(b, NULL, 0);
	printf("  nice %3d vs nice %3d on CPU0 for 3 s: %.2f s vs %.2f s "
	       "(ratio %.2f)\n", n1, n2, ca, cb, cb > 0 ? ca / cb : 0);
}

static const char *pname(int p)
{
	switch (p) {
	case SCHED_OTHER: return "SCHED_OTHER";
	case SCHED_FIFO: return "SCHED_FIFO";
	case SCHED_RR: return "SCHED_RR";
	case SCHED_BATCH: return "SCHED_BATCH";
	case SCHED_IDLE: return "SCHED_IDLE";
	case SCHED_DEADLINE: return "SCHED_DEADLINE";
	case SCHED_EXT: return "SCHED_EXT";
	}
	return "?";
}

static void set_and_show(int policy, int prio)
{
	struct sched_param sp = { .sched_priority = prio };
	struct timespec rr;

	if (sched_setscheduler(0, policy, &sp)) {
		printf("  %-14s prio %2d: %s\n", pname(policy), prio,
		       strerror(errno));
		return;
	}
	sched_getparam(0, &sp);
	printf("  now %-14s rt_priority %2d", pname(sched_getscheduler(0)),
	       sp.sched_priority);
	if (policy == SCHED_RR && !sched_rr_get_interval(0, &rr))
		printf(", RR timeslice %ld ms", rr.tv_nsec / 1000000);
	printf("\n");
}

static void deadline(void)
{
	struct dl_attr a = { .size = sizeof(a), .sched_policy = SCHED_DEADLINE,
		.sched_runtime = 2000000, .sched_deadline = 10000000,
		.sched_period = 10000000 };
	pid_t pid = fork();

	if (pid == 0) {
		struct dl_attr g;
		double t0;

		if (syscall(SYS_sched_setattr, 0, &a, 0)) {
			printf("  sched_setattr: %s\n", strerror(errno));
			exit(1);
		}
		memset(&g, 0, sizeof(g));
		syscall(SYS_sched_getattr, 0, &g, sizeof(g), 0);
		printf("  %s runtime %llu us, deadline %llu us, period %llu us\n",
		       pname(g.sched_policy),
		       (unsigned long long)g.sched_runtime / 1000,
		       (unsigned long long)g.sched_deadline / 1000,
		       (unsigned long long)g.sched_period / 1000);
		if (syscall(SYS_sched_getattr, 0, &g, sizeof(g), DL_DYNAMIC) == 0)
			printf("  DL_DYNAMIC: remaining runtime %llu us, "
			       "absolute deadline in %lld us\n",
			       (unsigned long long)g.sched_runtime / 1000,
			       (long long)((int64_t)g.sched_deadline - mono_ns())
			       / 1000);
		else
			printf("  DL_DYNAMIC: %s\n", strerror(errno));
		t0 = cpu_seconds(getpid());
		{
			int64_t end = mono_ns() + 2000000000LL;

			while (mono_ns() < end)
				;
		}
		printf("  busy loop for 2 s wall time used %.2f s of CPU\n",
		       cpu_seconds(getpid()) - t0);
		exit(0);
	}
	waitpid(pid, NULL, 0);
}

int main(void)
{
	static const int pol[] = { SCHED_OTHER, SCHED_BATCH, SCHED_IDLE,
				   SCHED_FIFO, SCHED_RR, SCHED_DEADLINE,
				   SCHED_EXT };
	unsigned int i;

	setvbuf(stdout, NULL, _IOLBF, 0);
	printf("1. priority ranges (sched_get_priority_min/max)\n");
	for (i = 0; i < sizeof(pol) / sizeof(pol[0]); i++)
		printf("  %-14s %2d..%2d\n", pname(pol[i]),
		       sched_get_priority_min(pol[i]),
		       sched_get_priority_max(pol[i]));

	printf("2. nice values and CPU shares (EEVDF weights)\n");
	nice_pair(0, 0);
	nice_pair(0, 5);
	nice_pair(0, 19);
	nice_pair(-5, 0);

	printf("3. policy switches\n");
	set_and_show(SCHED_BATCH, 0);
	set_and_show(SCHED_IDLE, 0);
	set_and_show(SCHED_FIFO, 10);
	set_and_show(SCHED_RR, 50);
	set_and_show(SCHED_FIFO, 100);
	set_and_show(SCHED_OTHER, 0);

	printf("4. SCHED_DEADLINE (2 ms every 10 ms)\n");
	deadline();
	return 0;
}
