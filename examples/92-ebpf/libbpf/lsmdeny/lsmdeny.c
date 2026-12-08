// SPDX-License-Identifier: BSD-3-Clause
/* lsmdeny.c - load and attach the BPF LSM program, then try to open each PATH.
 * usage: lsmdeny PATH...
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <bpf/libbpf.h>
#include "lsmdeny.skel.h"

static int print_libbpf(enum libbpf_print_level lvl, const char *fmt, va_list ap)
{
	if (lvl == LIBBPF_DEBUG)
		return 0;
	return vfprintf(stdout, fmt, ap);
}

int main(int argc, char **argv)
{
	struct lsmdeny_bpf *skel;
	int err, fd, i;

	libbpf_set_print(print_libbpf);
	skel = lsmdeny_bpf__open_and_load();
	if (!skel) {
		printf("lsmdeny: load failed: %s\n", strerror(errno));
		return 1;
	}
	err = lsmdeny_bpf__attach(skel);
	if (err) {
		printf("lsmdeny: attach failed: %s\n", strerror(-err));
		lsmdeny_bpf__destroy(skel);
		return 1;
	}
	for (i = 1; i < argc; i++) {
		fd = open(argv[i], O_RDONLY);
		printf("open(%s) = %d (%s)\n", argv[i], fd, fd < 0 ? strerror(errno) : "ok");
		if (fd >= 0)
			close(fd);
	}
	printf("denied=%llu\n", (unsigned long long)skel->bss->denied);
	lsmdeny_bpf__destroy(skel);
	return 0;
}
