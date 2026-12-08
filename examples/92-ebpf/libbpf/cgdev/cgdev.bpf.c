// SPDX-License-Identifier: GPL-2.0
/* cgdev.bpf.c - cgroup device controller in BPF (BPF_PROG_TYPE_CGROUP_DEVICE, 4.15).
 * On cgroup v2 this is THE device controller: there is no devices.allow file anymore.
 * Return 1 = allow, 0 = deny (-EPERM for open()/mknod()).
 * Policy: deny char device 1:5 (/dev/zero), allow everything else.
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>

char LICENSE[] SEC("license") = "GPL";

/* uapi <linux/bpf.h> anonymous enums, not present in vmlinux BTF */
#define DEVCG_DEV_CHAR (1U << 1)

__u64 checks = 0, denials = 0;

SEC("cgroup/dev")
int devpolicy(struct bpf_cgroup_dev_ctx *ctx)
{
	u32 type = ctx->access_type & 0xffff;		/* BPF_DEVCG_DEV_CHAR or _BLOCK */
	u32 access = ctx->access_type >> 16;		/* BPF_DEVCG_ACC_READ|WRITE|MKNOD */

	(void)access;
	__sync_fetch_and_add(&checks, 1);
	if (type == DEVCG_DEV_CHAR && ctx->major == 1 && ctx->minor == 5) {
		__sync_fetch_and_add(&denials, 1);
		return 0;
	}
	return 1;
}
