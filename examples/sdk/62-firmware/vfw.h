/* SPDX-License-Identifier: GPL-2.0 */
/*
 * vfw.h - image format of the vfw "device firmware", shared by the driver
 * (vfw.c) and the image generator (user/mkvfw.c). All fields little endian.
 *
 *   offset 0  magic "VFW1"
 *          4  major (u16), 6 minor (u16)
 *          8  payload length in bytes (u32)
 *         12  CRC-32 (IEEE 802.3, as zlib) of the payload (u32)
 *         16  payload
 */
#ifndef VFW_H
#define VFW_H

#define VFW_MAGIC	"VFW1"
#define VFW_HDR_SIZE	16
#define VFW_MAX_PAYLOAD	(64 * 1024)	/* size of the device's flash */

struct vfw_header {
	char magic[4];
	__le16 major;
	__le16 minor;
	__le32 len;
	__le32 crc;
};

#endif
