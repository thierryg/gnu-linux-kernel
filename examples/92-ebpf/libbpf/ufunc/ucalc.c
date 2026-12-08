// SPDX-License-Identifier: BSD-3-Clause
/* ucalc.c - the traced user program: calls compute() N times, one call every 10 ms. */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

__attribute__((noinline)) long compute(long a, long b)
{
	__asm__ volatile("" ::: "memory");	/* keep the call: not inlined, not folded */
	return a * b + 1;
}

int main(int argc, char **argv)
{
	int n = argc > 1 ? atoi(argv[1]) : 20;
	long sum = 0;

	for (int i = 0; i < n; i++) {
		sum += compute(i, i + 1);
		usleep(10000);
	}
	printf("ucalc: %d calls, sum=%ld\n", n, sum);
	return 0;
}
