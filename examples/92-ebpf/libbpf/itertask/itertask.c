// SPDX-License-Identifier: BSD-3-Clause
/* itertask.c - attach the task iterator, create an iterator fd, read() it to the end. */
#include <stdio.h>
#include <unistd.h>
#include <bpf/bpf.h>
#include <bpf/libbpf.h>
#include "itertask.skel.h"

int main(void)
{
	struct itertask_bpf *skel = itertask_bpf__open_and_load();
	struct bpf_link *link;
	char buf[4096];
	ssize_t n;
	int fd;

	if (!skel) return 1;
	link = bpf_program__attach_iter(skel->progs.dump_task, NULL);
	if (!link) return 1;
	fd = bpf_iter_create(bpf_link__fd(link));	/* each fd = one fresh traversal */
	if (fd < 0) return 1;
	while ((n = read(fd, buf, sizeof(buf))) > 0)
		fwrite(buf, 1, n, stdout);
	close(fd);
	bpf_link__destroy(link);
	itertask_bpf__destroy(skel);
	return 0;
}
