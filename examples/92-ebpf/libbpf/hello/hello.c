// SPDX-License-Identifier: BSD-3-Clause
/* hello.c - skeleton life cycle:
 * open -> set .rodata -> load -> attach -> use -> destroy */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "hello.skel.h"

int main(void)
{
	struct hello_bpf *skel = hello_bpf__open();

	if (!skel) return 1;
	skel->rodata->my_pid = getpid();
	if (hello_bpf__load(skel) || hello_bpf__attach(skel)) {
		hello_bpf__destroy(skel);
		return 1;
	}
	if (system("/bin/true; /bin/echo two execs"))
		printf("system() failed\n");
	printf("hello: the BPF program counted %llu execve() calls\n",
	       (unsigned long long)skel->bss->calls);
	hello_bpf__destroy(skel);
	return 0;
}
