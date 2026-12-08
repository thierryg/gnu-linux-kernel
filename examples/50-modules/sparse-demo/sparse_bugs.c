// SPDX-License-Identifier: GPL-2.0
/*
 * sparse_bugs.c - compiles with GCC without a single warning, yet every
 * function has a bug that only sparse reports: endianness (__bitwise types)
 * and address spaces (__user, __iomem).
 *
 * Self-contained on purpose: the lab's sparse 0.6.4 cannot parse 7.3 kernel
 * headers (__typeof_unqual__), so the kernel build disables C=1. The
 * annotations below are copied from include/linux/compiler_types.h, and
 * <linux/types.h> (UAPI) provides __be32/__le16 exactly as in the kernel.
 *
 *   gcc -Wall -Wextra -c sparse_bugs.c      -> silent
 *   sparse -Wbitwise sparse_bugs.c          -> 5 warnings
 */
#include <linux/types.h>
#include <arpa/inet.h>

#ifdef __CHECKER__
# define __user		__attribute__((noderef, address_space(__user)))
# define __iomem	__attribute__((noderef, address_space(__iomem)))
# define __force	__attribute__((force))
#else
# define __user
# define __iomem
# define __force
#endif

/* Minimal stand-ins for the kernel helpers, with the kernel's types */
static inline __be32 cpu_to_be32(__u32 x) { return (__force __be32)htonl(x); }
static inline __be16 cpu_to_be16(__u16 x) { return (__force __be16)htons(x); }
static inline __u32 be32_to_cpu(__be32 x) { return ntohl((__force __u32)x); }

struct sb_hdr {
	__be32 length;
	__le16 seq;
};

void sb_fill(struct sb_hdr *h, __u32 len, __u16 seq);
void sb_fill(struct sb_hdr *h, __u32 len, __u16 seq)
{
	h->length = len;		/* BUG: missing cpu_to_be32() */
	h->seq = cpu_to_be16(seq);	/* BUG: big-endian into __le16 */
}

__u32 sb_len(const struct sb_hdr *h);
__u32 sb_len(const struct sb_hdr *h)
{
	return h->length + 1;		/* BUG: arithmetic on __be32 */
}

__u32 sb_len_ok(const struct sb_hdr *h);
__u32 sb_len_ok(const struct sb_hdr *h)
{
	return be32_to_cpu(h->length) + 1;	/* correct */
}

int sb_peek(const int __user *uptr);
int sb_peek(const int __user *uptr)
{
	return *uptr;			/* BUG: dereferences a user pointer */
}

__u32 sb_reg(void __iomem *base);
__u32 sb_reg(void __iomem *base)
{
	return *(volatile __u32 *)base;	/* BUG: MMIO without readl() */
}
