// SPDX-License-Identifier: BSD-3-Clause
/*
 * sleepjitter.c - user-space view of the kernel timers: how late does
 * clock_nanosleep() wake up, as SCHED_OTHER and as SCHED_FIFO?
 * (hrtimers serve both; the difference is scheduling latency, and the
 * timer slack applied to normal tasks: 50 us by default, 0 for RT tasks.)
 *
 *   sleepjitter [period_us [loops]]
 */
#include <errno.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <time.h>

static long long ns(const struct timespec *t)
{
	return t->tv_sec * 1000000000LL + t->tv_nsec;
}

static int cmp(const void *a, const void *b)
{
	long long x = *(const long long *)a, y = *(const long long *)b;

	return x < y ? -1 : x > y;
}

static void run(const char *name, long period_us, int loops)
{
	long long *lat = calloc(loops, sizeof(*lat)), sum = 0;
	struct timespec next, now;
	int i;

	if (!lat)
		exit(1);
	clock_gettime(CLOCK_MONOTONIC, &next);
	for (i = 0; i < loops; i++) {
		next.tv_nsec += period_us * 1000;
		while (next.tv_nsec >= 1000000000) {
			next.tv_nsec -= 1000000000;
			next.tv_sec++;
		}
		/* absolute deadline: no drift from the loop's own cost */
		clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
		clock_gettime(CLOCK_MONOTONIC, &now);
		lat[i] = ns(&now) - ns(&next);
		sum += lat[i];
	}
	qsort(lat, loops, sizeof(*lat), cmp);
	printf("%-24s period %4ld us: min %6lld avg %6lld p99 %7lld max %7lld ns "
	       "late (slack %d ns)\n",
	       name, period_us, lat[0], sum / loops, lat[loops * 99 / 100],
	       lat[loops - 1], prctl(PR_GET_TIMERSLACK));
	free(lat);
}

int main(int argc, char **argv)
{
	long period_us = argc > 1 ? atol(argv[1]) : 1000;
	int loops = argc > 2 ? atoi(argv[2]) : 1000;
	struct sched_param sp = { .sched_priority = 80 };

	run("SCHED_OTHER", period_us, loops);
	prctl(PR_SET_TIMERSLACK, 1);	/* 1 ns: as small as allowed */
	run("SCHED_OTHER, slack 1 ns", period_us, loops);
	if (sched_setscheduler(0, SCHED_FIFO, &sp)) {
		fprintf(stderr, "SCHED_FIFO: %s\n", strerror(errno));
		return 1;
	}
	run("SCHED_FIFO 80", period_us, loops);
	return 0;
}
