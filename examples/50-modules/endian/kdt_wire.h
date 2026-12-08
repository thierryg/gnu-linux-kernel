/* SPDX-License-Identifier: GPL-2.0 */
/*
 * kdt_wire.h - an on-the-wire header with fixed-size, fixed-endianness
 * fields. __be16/__be32/__le32 are "bitwise" types: sparse (make C=1)
 * flags any use without the matching conversion helper.
 */
#ifndef KDT_WIRE_H
#define KDT_WIRE_H

#include <linux/types.h>

struct kdt_wire_hdr {
	__be16 magic;		/* network order, like TCP/IP headers */
	u8 version;
	u8 flags;
	__be32 length;
	__le32 seq;		/* little-endian, like PCI/USB/virtio */
} __packed;

#define KDT_WIRE_MAGIC 0x4b44	/* "KD" */

int kdt_wire_parse(const u8 *buf, size_t len, struct kdt_wire_hdr *out);
void kdt_wire_build(u8 *buf, u32 length, u32 seq);

#endif /* KDT_WIRE_H */
