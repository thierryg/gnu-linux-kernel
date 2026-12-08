// SPDX-License-Identifier: BSD-3-Clause
/* cgdev.c - create a cgroup, attach the device policy, run a shell command inside it.
 * usage: cgdev CGROUP_DIR 'shell command'
 */
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <bpf/libbpf.h>
#include "cgdev.skel.h"

int main(int argc, char **argv)
{
	struct cgdev_bpf *skel;
	struct bpf_link *link;
	char procs[256];
	int cg, st;
	pid_t pid;
	FILE *f;

	if (argc < 3) return 1;
	mkdir(argv[1], 0755);
	cg = open(argv[1], O_RDONLY | O_DIRECTORY);
	skel = cgdev_bpf__open_and_load();
	if (cg < 0 || !skel) return 1;
	link = bpf_program__attach_cgroup(skel->progs.devpolicy, cg);	/* BPF link */
	if (!link) return 1;
	pid = fork();
	if (pid == 0) {
		snprintf(procs, sizeof(procs), "%s/cgroup.procs", argv[1]);
		f = fopen(procs, "w");			/* move myself into the cgroup */
		if (!f) _exit(126);
		fprintf(f, "0\n");
		fclose(f);
		execl("/bin/sh", "sh", "-c", argv[2], (char *)NULL);
		_exit(127);
	}
	waitpid(pid, &st, 0);
	printf("cgdev: checks=%llu denials=%llu\n", (unsigned long long)skel->bss->checks,
	       (unsigned long long)skel->bss->denials);
	bpf_link__destroy(link);
	cgdev_bpf__destroy(skel);
	close(cg);
	rmdir(argv[1]);
	return 0;
}
