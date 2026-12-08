// SPDX-License-Identifier: BSD-3-Clause
/*
 * mkvfw.c - build a vfw firmware image (format in ../vfw.h).
 *
 *   mkvfw OUT MAJOR MINOR PAYLOAD_BYTES [corrupt]
 *
 * The payload is a deterministic pattern; "corrupt" flips one payload
 * byte after the CRC is computed, to test the driver's validation.
 */
#include <endian.h>
#include <linux/types.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../vfw.h"

/* CRC-32 (IEEE 802.3, reflected, poly 0xEDB88320): same as zlib/crc32_le. */
static uint32_t crc32(const uint8_t *p, size_t n)
{
	uint32_t c = 0xffffffff;
	int k;

	while (n--) {
		c ^= *p++;
		for (k = 0; k < 8; k++)
			c = (c >> 1) ^ (0xEDB88320 & -(c & 1));
	}
	return ~c;
}

int main(int argc, char **argv)
{
	struct vfw_header h;
	uint8_t *payload;
	size_t len, i;
	FILE *f;

	if (argc < 5) {
		fprintf(stderr, "usage: %s OUT MAJOR MINOR BYTES [corrupt]\n",
			argv[0]);
		return 2;
	}
	len = strtoul(argv[4], NULL, 0);
	payload = malloc(len ? len : 1);
	if (!payload)
		return 1;
	for (i = 0; i < len; i++)
		payload[i] = (uint8_t)(i * 7 + 3);

	memcpy(h.magic, VFW_MAGIC, 4);
	h.major = htole16(atoi(argv[2]));
	h.minor = htole16(atoi(argv[3]));
	h.len = htole32(len);
	h.crc = htole32(crc32(payload, len));
	if (argc > 5 && !strcmp(argv[5], "corrupt") && len)
		payload[len / 2] ^= 0xff;

	f = fopen(argv[1], "wb");
	if (!f || fwrite(&h, sizeof(h), 1, f) != 1 ||
	    fwrite(payload, 1, len, f) != len || fclose(f)) {
		perror(argv[1]);
		return 1;
	}
	printf("%s: v%s.%s, %zu payload bytes, crc32 %08x\n", argv[1],
	       argv[2], argv[3], len, le32toh(h.crc));
	free(payload);
	return 0;
}
