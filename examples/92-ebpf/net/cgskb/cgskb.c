// SPDX-License-Identifier: BSD-3-Clause
/* cgskb.c - attach the egress program to a new cgroup, run a command in it, report.
 * usage: cgskb CGROUP_DIR 'shell command'
 */
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <bpf/libbpf.h>
#include "cgskb.skel.h"

int main(int argc, char **argv)
{
	struct cgskb_bpf *skel;
	struct bpf_link *link;
	char procs[256];
	int cg, st;
	pid_t pid;
	FILE *f;

	if (argc < 3) return 1;
	mkdir(argv[1], 0755);
	cg = open(argv[1], O_RDONLY | O_DIRECTORY);
	skel = cgskb_bpf__open_and_load();
	if (cg < 0 || !skel) return 1;
	link = bpf_program__attach_cgroup(skel->progs.egress, cg);
	if (!link) return 1;
	pid = fork();
	if (pid == 0) {
		snprintf(procs, sizeof(procs), "%s/cgroup.procs", argv[1]);
		f = fopen(procs, "w");
		if (!f) _exit(126);
		fprintf(f, "0\n");
		fclose(f);
		execl("/bin/sh", "sh", "-c", argv[2], (char *)NULL);
		_exit(127);
	}
	waitpid(pid, &st, 0);
	printf("cgskb: egress %llu pkts %llu bytes, dropped %llu\n",
	       (unsigned long long)skel->bss->egress_pkts,
	       (unsigned long long)skel->bss->egress_bytes,
	       (unsigned long long)skel->bss->dropped);
	bpf_link__destroy(link);
	cgskb_bpf__destroy(skel);
	close(cg);
	rmdir(argv[1]);
	return 0;
}
