// SPDX-License-Identifier: BSD-3-Clause
/* ufunc.c - attach ufunc.bpf.o to compute() of BINARY by symbol name, run BINARY,
 * print the first calls seen by the uprobe/uretprobe pair.
 * usage: ufunc BINARY [ARGS...]
 */
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>
#include <bpf/libbpf.h>
#include "ufunc.h"
#include "ufunc.skel.h"

int main(int argc, char **argv)
{
	LIBBPF_OPTS(bpf_uprobe_opts, uo, .func_name = "compute");
	struct ufunc_bpf *skel;
	struct bpf_link *l1, *l2;
	int status;
	pid_t child;

	if (argc < 2) {
		fprintf(stderr, "usage: %s BINARY [ARGS]\n", argv[0]);
		return 1;
	}
	skel = ufunc_bpf__open_and_load();
	if (!skel) return 1;
	/* pid -1: every process running BINARY; libbpf resolves "compute" to a file offset */
	l1 = bpf_program__attach_uprobe_opts(skel->progs.compute_entry, -1, argv[1], 0, &uo);
	uo.retprobe = true;
	l2 = bpf_program__attach_uprobe_opts(skel->progs.compute_exit, -1, argv[1], 0, &uo);
	if (!l1 || !l2) {
		fprintf(stderr, "attach failed\n");
		return 1;
	}
	child = fork();
	if (child == 0) {
		execv(argv[1], argv + 1);
		_exit(127);
	}
	waitpid(child, &status, 0);
	printf("uprobe hits: %llu, uretprobe hits: %llu\n",
	       (unsigned long long)skel->bss->ncalls, (unsigned long long)skel->bss->nret);
	for (int i = 0; i < 8 && i < (int)skel->bss->nret; i++)
		printf("  compute(%ld, %ld) = %ld   [%llu ns]\n", skel->bss->calls[i].a,
		       skel->bss->calls[i].b, skel->bss->calls[i].ret,
		       (unsigned long long)skel->bss->calls[i].ns);
	bpf_link__destroy(l1);
	bpf_link__destroy(l2);
	ufunc_bpf__destroy(skel);
	return 0;
}
