/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
/*
 * ring_ioctl.h - ioctl ABI of the "ring" character driver, shared by the
 * module and the user-space programs (the role of include/uapi/ in-tree).
 * Only fixed-size __u32/__u64 fields: the layout is identical for 32-bit and
 * 64-bit user space, so compat_ioctl can be compat_ptr_ioctl().
 */
#ifndef RING_IOCTL_H
#define RING_IOCTL_H

#include <linux/ioctl.h>
#include <linux/types.h>

struct ring_stats {
	__u64 bytes_in;		/* accepted by write() */
	__u64 bytes_out;	/* returned by read() */
	__u32 read_waits;	/* times a reader slept on an empty ring */
	__u32 write_waits;	/* times a writer slept on a full ring */
};

#define RING_IOC_MAGIC	'r'	/* see Documentation/userspace-api/ioctl/ioctl-number.rst */
#define RING_IOCRESET	_IO(RING_IOC_MAGIC, 0)			/* drop the data */
#define RING_IOCGSIZE	_IOR(RING_IOC_MAGIC, 1, __u32)		/* capacity */
#define RING_IOCGCOUNT	_IOR(RING_IOC_MAGIC, 2, __u32)		/* bytes queued */
#define RING_IOCGSTATS	_IOR(RING_IOC_MAGIC, 3, struct ring_stats)
#define RING_IOCSSIZE	_IOW(RING_IOC_MAGIC, 4, __u32)		/* resize if empty */
#define RING_IOC_MAXNR	4

#endif
