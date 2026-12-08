// SPDX-License-Identifier: GPL-2.0
/*
 * kdt_wire.c - build and parse the header, endian-safe and
 * alignment-safe (the buffer can start at any byte address).
 */
#include <linux/errno.h>
#include <linux/string.h>
#include <linux/unaligned.h>
#include "kdt_wire.h"

void kdt_wire_build(u8 *buf, u32 length, u32 seq)
{
	struct kdt_wire_hdr h = {
		.magic = cpu_to_be16(KDT_WIRE_MAGIC),
		.version = 1,
		.flags = 0x80,
		.length = cpu_to_be32(length),
		.seq = cpu_to_le32(seq),
	};

	memcpy(buf, &h, sizeof(h));
}

int kdt_wire_parse(const u8 *buf, size_t len, struct kdt_wire_hdr *out)
{
	if (len < sizeof(*out))
		return -EMSGSIZE;
	/* get_unaligned_*(): never dereference a misaligned u32 pointer */
	if (get_unaligned_be16(buf) != KDT_WIRE_MAGIC)
		return -EBADMSG;
	memcpy(out, buf, sizeof(*out));
	return 0;
}
