// SPDX-License-Identifier: BSD-3-Clause
/* sockmap.c - attach the sockops program to the root cgroup and the sk_msg program to
 * the SOCKHASH, run a shell command (a TCP exchange on port 5555), print the counters.
 * usage: sockmap 'shell command'
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <bpf/bpf.h>
#include <bpf/libbpf.h>
#include "sockmap.skel.h"

int main(int argc, char **argv)
{
	struct sockmap_bpf *skel;
	struct bpf_link *l1;
	int cg, map_fd, msg_fd, ret;

	if (argc < 2) return 1;
	skel = sockmap_bpf__open_and_load();
	cg = open("/sys/fs/cgroup", O_RDONLY | O_DIRECTORY);
	if (!skel || cg < 0) return 1;
	l1 = bpf_program__attach_cgroup(skel->progs.add_established, cg);
	map_fd = bpf_map__fd(skel->maps.socks);
	msg_fd = bpf_program__fd(skel->progs.redirect_to_peer);
	/* sk_msg programs attach to a map, not to a hook: every socket in the map runs it */
	if (!l1 || bpf_prog_attach(msg_fd, map_fd, BPF_SK_MSG_VERDICT, 0)) {
		perror("attach");
		return 1;
	}
	ret = system(argv[1]);
	printf("sockmap: sockets added %llu, messages redirected %llu (%llu bytes), cmd=%d\n",
	       (unsigned long long)skel->bss->added, (unsigned long long)skel->bss->redirected,
	       (unsigned long long)skel->bss->redirected_bytes, ret);
	bpf_prog_detach2(msg_fd, map_fd, BPF_SK_MSG_VERDICT);
	bpf_link__destroy(l1);
	sockmap_bpf__destroy(skel);
	return 0;
}
