// SPDX-License-Identifier: GPL-2.0
/*
 * kdt_kv.c - two small helpers worth unit-testing:
 *   kdt_parse_kv() parses "name=value" (name: [a-z0-9_]+, value: u32 in
 *                  any kstrtou32() base) and returns 0 or a negative errno;
 *   kdt_csum16()   computes the RFC 1071 Internet checksum of a buffer.
 */
#include <linux/ctype.h>
#include <linux/errno.h>
#include <linux/export.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/string.h>
#include "kdt_kv.h"

int kdt_parse_kv(const char *s, char *key, size_t keylen, u32 *val)
{
	const char *eq = strchr(s, '=');
	size_t n;
	const char *p;

	if (!eq || eq == s)
		return -EINVAL;
	n = eq - s;
	if (n >= keylen)
		return -ENAMETOOLONG;
	for (p = s; p < eq; p++)
		if (!islower(*p) && !isdigit(*p) && *p != '_')
			return -EINVAL;
	memcpy(key, s, n);
	key[n] = '\0';
	return kstrtou32(eq + 1, 0, val);	/* -EINVAL or -ERANGE */
}
EXPORT_SYMBOL_GPL(kdt_parse_kv);

u16 kdt_csum16(const u8 *buf, size_t len)
{
	u32 sum = 0;

	while (len > 1) {
		sum += (buf[0] << 8) | buf[1];	/* big-endian 16-bit words */
		buf += 2;
		len -= 2;
	}
	if (len)
		sum += buf[0] << 8;		/* pad the odd byte */
	while (sum >> 16)
		sum = (sum & 0xffff) + (sum >> 16);
	return ~sum & 0xffff;
}
EXPORT_SYMBOL_GPL(kdt_csum16);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("kdtdemo helpers (key=value parser, Internet checksum)");
