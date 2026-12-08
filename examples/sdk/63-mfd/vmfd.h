/* SPDX-License-Identifier: GPL-2.0 */
/*
 * vmfd.h - register map of the "vmfd" multi-function chip, shared by the
 * core driver and its cell drivers (in-tree: include/linux/mfd/<chip>.h).
 */
#ifndef VMFD_H
#define VMFD_H

#include <linux/bits.h>

#define VMFD_CHIP_ID		0x00	/* RO, reads VMFD_ID              */
#define VMFD_GPIO_DIR		0x01	/* bit n: 1 = output              */
#define VMFD_GPIO_OUT		0x02	/* output latch                   */
#define VMFD_GPIO_IN		0x03	/* RO, volatile: pin levels       */
#define VMFD_LED		0x04	/* LED brightness 0..255          */
#define VMFD_TEMP		0x05	/* RO, volatile: degrees C        */
#define VMFD_TEMP_HIGH		0x06	/* alert threshold, degrees C     */
#define VMFD_IRQ_STATUS		0x07	/* volatile, write 1 to clear     */
#define VMFD_IRQ_MASK		0x08	/* bit n: 1 = interrupt masked    */
#define VMFD_STATUS		0x09	/* RO, volatile: bit 0 VBUS       */
#define VMFD_MAX_REG		VMFD_STATUS

#define VMFD_ID			0x5a
#define VMFD_NGPIO		4
#define VMFD_STATUS_VBUS	BIT(0)

/* hardware interrupt numbers inside the chip (bits of IRQ_STATUS) */
#define VMFD_IRQ_TEMP		0
#define VMFD_IRQ_VBUS		1
#define VMFD_NR_IRQS		2

#endif
