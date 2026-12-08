// SPDX-License-Identifier: BSD-3-Clause
/* uprobe_target.c - a user program with a function worth probing:
 * uprobes (3.5+) put a breakpoint in the page cache copy of the binary,
 * so every process running it hits the probe, without ptrace. */
#include <stdio.h>
#include <stdlib.h>

__attribute__((noinline)) long compute(long x, const char *tag)
{
	long r = x * x + 1;

	if (tag[0] == '!')	/* keep tag used */
		r++;
	return r;
}

int main(int argc, char **argv)
{
	int n = argc > 1 ? atoi(argv[1]) : 3;
	long sum = 0;

	for (int i = 1; i <= n; i++)
		sum += compute(i, "loop");
	printf("sum=%ld\n", sum);
	return 0;
}
