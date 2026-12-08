// SPDX-License-Identifier: BSD-3-Clause
/* jitdump.c - write the JIT-compiled machine code of a pinned BPF program to a file.
 * usage: jitdump /sys/fs/bpf/PROG OUT.bin
 * bpftool's "prog dump jited" needs a bpftool built with a disassembler (LLVM or
 * libbfd); Debian's is not. The raw bytes come from BPF_OBJ_GET_INFO_BY_FD
 * (jited_prog_insns), the same call bpftool makes; objdump then disassembles them:
 *   objdump -D -b binary -mi386:x86-64 OUT.bin
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <bpf/bpf.h>

int main(int argc, char **argv)
{
	struct bpf_prog_info info;
	__u32 len = sizeof(info), n;
	unsigned char *buf;
	FILE *f;
	int fd;

	if (argc != 3) {
		fprintf(stderr, "usage: jitdump /sys/fs/bpf/PROG OUT.bin\n");
		return 2;
	}
	fd = bpf_obj_get(argv[1]);
	memset(&info, 0, sizeof(info));
	if (fd < 0 || bpf_prog_get_info_by_fd(fd, &info, &len)) {
		perror(argv[1]);
		return 1;
	}
	n = info.jited_prog_len;	/* first call: sizes only */
	if (!n) {
		fprintf(stderr, "%s: not JIT-compiled\n", argv[1]);
		return 1;
	}
	buf = malloc(n);
	memset(&info, 0, sizeof(info));
	info.jited_prog_len = n;
	info.jited_prog_insns = (__u64)(unsigned long)buf;
	len = sizeof(info);
	if (!buf || bpf_prog_get_info_by_fd(fd, &info, &len)) {	/* second: the bytes */
		perror("bpf_prog_get_info_by_fd");
		return 1;
	}
	f = fopen(argv[2], "w");
	if (!f || fwrite(buf, 1, n, f) != n) {
		perror(argv[2]);
		return 1;
	}
	fclose(f);
	printf("%s: %u bytes of x86-64 code written to %s\n", argv[1], n, argv[2]);
	return 0;
}
