// SPDX-License-Identifier: BSD-3-Clause
/* tcpbytes.c - print per-process TCP TX/RX bytes after N seconds (default 3). */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <bpf/bpf.h>
#include <bpf/libbpf.h>
#include "tcpbytes.h"
#include "tcpbytes.skel.h"

int main(int argc, char **argv)
{
	int secs = argc > 1 ? atoi(argv[1]) : 3, fd;
	struct tcpbytes_bpf *skel = tcpbytes_bpf__open_and_load();
	unsigned int key, next, *prev = NULL;
	struct tcpstat s;

	if (!skel || tcpbytes_bpf__attach(skel)) {
		fprintf(stderr, "open/load/attach failed\n");
		return 1;
	}
	printf("Counting TCP bytes for %d s...\n", secs);
	fflush(stdout);
	sleep(secs);
	fd = bpf_map__fd(skel->maps.stats);
	printf("%-7s %-16s %12s %12s\n", "PID", "COMM", "TX_KB", "RX_KB");
	while (!bpf_map_get_next_key(fd, prev, &next)) {	/* iterate the hash map */
		if (!bpf_map_lookup_elem(fd, &next, &s))
			printf("%-7u %-16s %12llu %12llu\n", next, s.comm, s.tx / 1024,
			       s.rx / 1024);
		key = next;
		prev = &key;
	}
	tcpbytes_bpf__destroy(skel);
	return 0;
}
