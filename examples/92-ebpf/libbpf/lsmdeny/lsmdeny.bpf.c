// SPDX-License-Identifier: GPL-2.0
/* lsmdeny.bpf.c - BPF LSM (KRSI, 5.7+): refuse to open any file named "secret.txt".
 * Needs CONFIG_BPF_LSM=y AND "bpf" in the active LSM list (CONFIG_LSM or lsm= on the
 * kernel command line). The program attaches to the bpf_lsm_file_open() stub through a
 * BPF trampoline; a non-zero return value (-EPERM) becomes the hook's verdict.
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_tracing.h>

#define EPERM 1
char LICENSE[] SEC("license") = "GPL";

__u64 denied = 0;

SEC("lsm/file_open")
int BPF_PROG(deny_secret, struct file *file, int ret)
{
	const unsigned char *name;
	char buf[16] = {};
	static const char want[] = "secret.txt";

	if (ret)		/* an earlier LSM already refused: keep its verdict */
		return ret;
	name = file->f_path.dentry->d_name.name;
	bpf_probe_read_kernel_str(buf, sizeof(buf), name);
	for (int i = 0; i < (int)sizeof(want); i++)
		if (buf[i] != want[i])
			return 0;
	__sync_fetch_and_add(&denied, 1);
	return -EPERM;
}
