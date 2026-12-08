/* SPDX-License-Identifier: GPL-2.0 */
#ifndef KDT_KV_H
#define KDT_KV_H

#include <linux/types.h>

int kdt_parse_kv(const char *s, char *key, size_t keylen, u32 *val);
u16 kdt_csum16(const u8 *buf, size_t len);

#endif
