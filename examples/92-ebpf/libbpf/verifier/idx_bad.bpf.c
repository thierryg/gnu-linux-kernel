// SPDX-License-Identifier: GPL-2.0
/* idx_bad.bpf.c - REJECTED: an index taken from the context indexes a map value with no
 * upper bound: "invalid access to map value ... R1 unbounded memory access".
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>

char LICENSE[] SEC("license") = "GPL";

struct slots { u64 v[16]; };
struct {
	__uint(type, BPF_MAP_TYPE_ARRAY);
	__uint(max_entries, 1);
	__type(key, u32);
	__type(value, struct slots);
} tbl SEC(".maps");

SEC("xdp")
int idx_bad(struct xdp_md *ctx)
{
	u32 zero = 0, i = ctx->rx_queue_index;	/* unknown 32-bit value */
	struct slots *s = bpf_map_lookup_elem(&tbl, &zero);

	if (!s)
		return XDP_PASS;
	s->v[i]++;				/* BUG: i may be >= 16 */
	return XDP_PASS;
}
