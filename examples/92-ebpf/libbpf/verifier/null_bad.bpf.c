// SPDX-License-Identifier: GPL-2.0
/* null_bad.bpf.c - REJECTED: bpf_map_lookup_elem() may return NULL; the verifier
 * tracks R0 as "map_value_or_null" and refuses the dereference.
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>

char LICENSE[] SEC("license") = "GPL";

struct {
	__uint(type, BPF_MAP_TYPE_HASH);
	__uint(max_entries, 64);
	__type(key, u32);
	__type(value, u64);
} counts SEC(".maps");

SEC("xdp")
int count_bad(struct xdp_md *ctx)
{
	u32 key = ctx->ingress_ifindex;
	u64 *v = bpf_map_lookup_elem(&counts, &key);

	*v += 1;			/* BUG: no NULL check */
	return XDP_PASS;
}
