/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
/*
 * sdkedu.h - user-space API of /dev/sdkeduN (one node per edu PCI function).
 *
 *   read()/write()   copy through the device's 4 KiB DMA buffer, using a
 *                    streaming DMA mapping (offset = file position)
 *   mmap()           maps the driver's 4 KiB coherent DMA buffer
 *   ioctl()          factorial unit, DMA between the coherent buffer and the
 *                    device buffer, statistics
 */
#ifndef _UAPI_SDKEDU_H
#define _UAPI_SDKEDU_H

#include <linux/ioctl.h>
#include <linux/types.h>

#define SDKEDU_BUF_SIZE		4096

struct sdkedu_dma {
	__u32 len;		/* bytes, 1..4096 */
	__u32 offset;		/* offset in both buffers; offset + len <= 4096 */
};

struct sdkedu_stats {
	__u64 irqs;		/* interrupts handled */
	__u64 dma_bytes;	/* bytes moved by the DMA engine */
	__u32 factorials;	/* factorials computed */
	__u32 irq_type;		/* 0 INTx, 1 MSI, 2 MSI-X */
};

#define SDKEDU_IOC_MAGIC	0xE6
/* in: n, out: n! (32-bit, wraps like the hardware) */
#define SDKEDU_IOC_FACTORIAL	_IOWR(SDKEDU_IOC_MAGIC, 0, __u32)
/* coherent buffer -> device buffer / device buffer -> coherent buffer */
#define SDKEDU_IOC_DMA_TO_DEV	_IOW(SDKEDU_IOC_MAGIC, 1, struct sdkedu_dma)
#define SDKEDU_IOC_DMA_FROM_DEV	_IOW(SDKEDU_IOC_MAGIC, 2, struct sdkedu_dma)
#define SDKEDU_IOC_GET_STATS	_IOR(SDKEDU_IOC_MAGIC, 3, struct sdkedu_stats)

#endif
