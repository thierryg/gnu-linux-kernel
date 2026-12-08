// SPDX-License-Identifier: BSD-3-Clause
/*
 * endian_user.c - the same byte-order questions from user space, with the
 * UAPI fixed-size types (__u32, __be32 from <linux/types.h>) and the libc
 * helpers (htonl, htobe32, le32toh).
 */
#include <arpa/inet.h>
#include <endian.h>
#include <linux/types.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
	__u32 x = 0x11223344;
	unsigned char b[4];
	__be32 be = htonl(x);	/* sparse-style type, plain integer for gcc */

	memcpy(b, &x, 4);
	printf("host order: %s, 0x%08x in memory: %02x %02x %02x %02x\n",
	       b[0] == 0x44 ? "little-endian" : "big-endian", x, b[0], b[1],
	       b[2], b[3]);
	memcpy(b, &be, 4);
	printf("htonl/htobe32: %02x %02x %02x %02x (network order)\n",
	       b[0], b[1], b[2], b[3]);
	printf("htole32(x)=0x%08x be32toh(htobe32(x))=0x%08x\n", htole32(x),
	       be32toh(htobe32(x)));
	printf("sizeof: __u8=%zu __u16=%zu __u32=%zu __u64=%zu long=%zu ptr=%zu\n",
	       sizeof(__u8), sizeof(__u16), sizeof(__u32), sizeof(__u64),
	       sizeof(long), sizeof(void *));
	return 0;
}
