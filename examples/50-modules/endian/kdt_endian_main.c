// SPDX-License-Identifier: GPL-2.0
/*
 * kdt_endian_main.c - portability tour: type sizes on this ABI, byte order,
 * conversion helpers, unaligned access, and the wire header round trip.
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/module.h>
#include <linux/swab.h>
#include <linux/unaligned.h>
#include "kdt_wire.h"

static int __init kdt_endian_init(void)
{
	u32 x = 0x11223344;
	u8 *p = (u8 *)&x;
	u8 frame[1 + sizeof(struct kdt_wire_hdr)];
	struct kdt_wire_hdr h;
	int ret;

	pr_info("sizeof: long=%zu ptr=%zu u64=%zu size_t=%zu hdr=%zu\n",
		sizeof(long), sizeof(void *), sizeof(u64), sizeof(size_t),
		sizeof(struct kdt_wire_hdr));
	pr_info("byte order: %s (x=0x%08x stored as %02x %02x %02x %02x)\n",
		IS_ENABLED(CONFIG_CPU_BIG_ENDIAN) ? "big" : "little",
		x, p[0], p[1], p[2], p[3]);
	pr_info("cpu_to_be32=0x%08x cpu_to_le32=0x%08x swab32=0x%08x\n",
		(__force u32)cpu_to_be32(x), (__force u32)cpu_to_le32(x),
		swab32(x));

	/* Build at offset 1: every multi-byte field is misaligned. */
	kdt_wire_build(frame + 1, 1500, 7);
	pr_info("wire: %*ph\n", (int)sizeof(h), frame + 1);
	ret = kdt_wire_parse(frame + 1, sizeof(frame) - 1, &h);
	if (ret)
		return ret;
	pr_info("parsed: magic=%#x len=%u seq=%u (be32 at +4 read %u)\n",
		be16_to_cpu(h.magic), be32_to_cpu(h.length),
		le32_to_cpu(h.seq), get_unaligned_be32(frame + 1 + 4));

	frame[1] ^= 0xff;	/* corrupt the magic */
	ret = kdt_wire_parse(frame + 1, sizeof(frame) - 1, &h);
	pr_info("corrupted frame: %d (%pe)\n", ret, ERR_PTR(ret));
	return 0;
}

static void __exit kdt_endian_exit(void)
{
	pr_debug("exit (pr_debug is compiled in: ccflags-y has -DDEBUG)\n");
}

module_init(kdt_endian_init);
module_exit(kdt_endian_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("Endianness and portability demo (multi-file module)");
