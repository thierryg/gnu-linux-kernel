// SPDX-License-Identifier: BSD-3-Clause
/* vfslat.c - load vfslat.bpf.o, wait, print the log2 histogram of vfs_read() latency.
 * usage: vfslat [-c COMM] [-d SECONDS]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <bpf/bpf.h>
#include <bpf/libbpf.h>
#include "vfslat.skel.h"

#define NSLOTS 32

static void print_hist(int fd)
{
	int ncpu = libbpf_num_possible_cpus();
	unsigned long long v[NSLOTS] = {}, max = 0, vals[512];
	unsigned int i, c, last = 0;

	for (i = 0; i < NSLOTS; i++) {
		if (bpf_map_lookup_elem(fd, &i, vals))	/* per-CPU map: one value per CPU */
			continue;
		for (c = 0; c < (unsigned int)ncpu; c++)
			v[i] += vals[c];
		if (v[i] > max) max = v[i];
		if (v[i]) last = i;
	}
	printf("%24s : %-8s |%-40s|\n", "nsecs", "count", "distribution");
	for (i = 0; i <= last; i++) {
		unsigned long long lo = i ? 1ULL << i : 0, hi = (1ULL << (i + 1)) - 1;
		int n = max ? (int)(v[i] * 40 / max) : 0;
		char bar[41];

		memset(bar, '*', n);
		bar[n] = 0;
		printf("%10llu -> %-10llu : %-8llu |%-40s|\n", lo, hi, v[i], bar);
	}
}

int main(int argc, char **argv)
{
	struct vfslat_bpf *skel;
	int opt, secs = 3;
	const char *comm = NULL;

	while ((opt = getopt(argc, argv, "c:d:")) != -1) {
		if (opt == 'c') comm = optarg;
		else if (opt == 'd') secs = atoi(optarg);
		else return 1;
	}
	skel = vfslat_bpf__open();
	if (!skel) return 1;
	if (comm)
		strncpy((char *)skel->rodata->target_comm, comm, 15);
	if (vfslat_bpf__load(skel) || vfslat_bpf__attach(skel)) {
		fprintf(stderr, "load/attach failed\n");
		vfslat_bpf__destroy(skel);
		return 1;
	}
	printf("Tracing vfs_read() latency%s%s for %d s...\n", comm ? " of " : "",
	       comm ? comm : "", secs);
	fflush(stdout);
	sleep(secs);
	print_hist(bpf_map__fd(skel->maps.hist));
	printf("bytes read (fexit return values > 0): %llu\n",
	       (unsigned long long)skel->bss->total_bytes);	/* .bss is mmap()ed */
	vfslat_bpf__destroy(skel);
	return 0;
}
