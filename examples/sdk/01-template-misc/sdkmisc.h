/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
/*
 * sdkmisc.h - user-space API of /dev/sdkmisc (shared by the driver and its
 * users; in-tree it would live in include/uapi/linux/). Only fixed-size
 * types (__u32, __u64), no pointers, no padding holes: the same layout for
 * 32-bit and 64-bit user space, so compat_ioctl needs no translation.
 */
#ifndef _UAPI_SDKMISC_H
#define _UAPI_SDKMISC_H

#include <linux/ioctl.h>
#include <linux/types.h>

struct sdkmisc_stats {
	__u32 size;		/* FIFO capacity in bytes */
	__u32 used;		/* bytes waiting to be read */
	__u64 bytes_in;		/* total written */
	__u64 bytes_out;	/* total read */
	__u32 openers;		/* current number of open file descriptions */
	__u32 reserved;		/* keeps the size a multiple of 8; must be 0 */
};

/* Free magic number: see Documentation/userspace-api/ioctl/ioctl-number.rst */
#define SDKMISC_IOC_MAGIC	0xE5
#define SDKMISC_IOC_GET_STATS	_IOR(SDKMISC_IOC_MAGIC, 0, struct sdkmisc_stats)
#define SDKMISC_IOC_RESET	_IO(SDKMISC_IOC_MAGIC, 1)
#define SDKMISC_IOC_SET_UPPER	_IOW(SDKMISC_IOC_MAGIC, 2, __u32)

#endif
