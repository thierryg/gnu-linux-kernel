/* SPDX-License-Identifier: GPL-2.0 */
/*
 * kdt_misc_ioctl.h - ioctl ABI shared by kdt_cmisc.ko, kdt_rust_misc.ko and
 * the user-space test. Fixed-size __s32 because it crosses the boundary.
 */
#ifndef KDT_MISC_IOCTL_H
#define KDT_MISC_IOCTL_H

#include <linux/ioctl.h>
#include <linux/types.h>

#define KDT_MISC_HELLO		_IO('K', 0x80)
#define KDT_MISC_GET_VALUE	_IOR('K', 0x81, __s32)
#define KDT_MISC_SET_VALUE	_IOW('K', 0x82, __s32)

#endif
