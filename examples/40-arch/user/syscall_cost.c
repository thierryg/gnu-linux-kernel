// SPDX-License-Identifier: BSD-3-Clause
/*
 * syscall_cost.c - what a user -> kernel -> user transition costs.
 * Compares a plain function call, a real system call (getppid), and
 * clock_gettime() through the vDSO (no mode switch) and through the
 * raw syscall instruction.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <sys/auxv.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define N 1000000

static double ns(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1e9 + ts.tv_nsec;
}

__attribute__((noinline)) static long plain_function(long x)
{
	__asm__ volatile("" : "+r"(x));
	return x + 1;
}

int main(void)
{
	struct timespec ts;
	volatile long sink = 0;
	double t;
	int i;

	printf("vDSO mapped at %#lx (AT_SYSINFO_EHDR)\n",
	       getauxval(AT_SYSINFO_EHDR));

	t = ns();
	for (i = 0; i < N; i++)
		sink += plain_function(i);
	printf("%-34s %7.1f ns/call\n", "function call", (ns() - t) / N);

	t = ns();
	for (i = 0; i < N; i++)
		sink += syscall(SYS_getppid);
	printf("%-34s %7.1f ns/call\n", "syscall(SYS_getppid)", (ns() - t) / N);

	t = ns();
	for (i = 0; i < N; i++)
		clock_gettime(CLOCK_MONOTONIC, &ts);
	printf("%-34s %7.1f ns/call\n", "clock_gettime() via vDSO", (ns() - t) / N);

	t = ns();
	for (i = 0; i < N; i++)
		syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &ts);
	printf("%-34s %7.1f ns/call\n", "syscall(SYS_clock_gettime)",
	       (ns() - t) / N);
	return sink == 42;
}
