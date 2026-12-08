// SPDX-License-Identifier: GPL-2.0
/*
 * pio_mmio.c - port I/O and memory-mapped I/O on x86, on hardware every
 * QEMU PC has:
 *   - QEMU's ISA "pc-testdev" (-device pc-testdev): a 32-bit latch at I/O
 *     port 0xe0 (read returns what was written), unclaimed by any driver;
 *   - the CMOS RTC at ports 0x70/0x71, owned by the rtc_cmos driver: we may
 *     not request it, but may read it under the exported rtc_lock;
 *   - the HPET registers at physical address 0xfed00000 (ioremap + readl/q).
 * It also shows ioport_map(): ioread32() then works on a port as on MMIO.
 */
#include <linux/module.h>
#include <linux/ioport.h>
#include <linux/io.h>
#include <linux/delay.h>
#include <linux/spinlock.h>
#include <linux/mc146818rtc.h>
#include <linux/bcd.h>

#define TESTDEV_PORT	0xe0
#define TESTDEV_LEN	4
#define HPET_PHYS	0xfed00000UL
#define HPET_LEN	0x400
#define HPET_ID		0x000	/* capabilities: [63:32] period in fs */
#define HPET_CFG	0x010	/* bit 0: counter enabled */
#define HPET_COUNTER	0x0f0

static struct resource *pio_res;

static void port_io(void)
{
	void __iomem *cookie;
	u32 back[3];
	u8 b;

	pio_res = request_region(TESTDEV_PORT, TESTDEV_LEN, "svc-testdev");
	pr_info("pio: request_region(0x%x, %d) %s\n", TESTDEV_PORT, TESTDEV_LEN,
		pio_res ? "granted" : "refused (busy)");

	outl(0xdeadbeef, TESTDEV_PORT);			/* 32-bit write */
	pr_info("pio: outl(0xdeadbeef) -> inl = %#x, inw = %#x, inb = %#x\n",
		inl(TESTDEV_PORT), inw(TESTDEV_PORT), inb(TESTDEV_PORT));
	outb_p(0x42, TESTDEV_PORT);	/* _p: followed by a write to port 0x80 */
	b = inb_p(TESTDEV_PORT);
	pr_info("pio: outb_p(0x42) -> inb_p = %#x\n", b);

	/* string I/O: "rep insl" reads the same port 3 times */
	outl(0x11223344, TESTDEV_PORT);
	insl(TESTDEV_PORT, back, 3);
	pr_info("pio: insl x3 = %#x %#x %#x\n", back[0], back[1], back[2]);

	/* the iomap layer: one accessor for ports and MMIO */
	cookie = ioport_map(TESTDEV_PORT, TESTDEV_LEN);
	if (cookie) {
		iowrite32(0xcafef00d, cookie);
		pr_info("pio: ioport_map cookie %p, ioread32 = %#x\n",
			cookie, ioread32(cookie));
		ioport_unmap(cookie);
	}
}

static void cmos_rtc(void)
{
	struct resource *r = request_region(RTC_PORT(0), 2, "svc-rtc");
	unsigned long flags;
	u8 sec, min, hour, regb;

	pr_info("pio: request_region(0x70, 2) %s\n",
		r ? "granted (unexpected)" : "refused: rtc_cmos owns it");
	if (r)
		release_region(RTC_PORT(0), 2);

	/* the index/data pair must not be interleaved with the RTC driver */
	spin_lock_irqsave(&rtc_lock, flags);
	outb(RTC_SECONDS, RTC_PORT(0));
	sec = inb(RTC_PORT(1));
	outb(RTC_MINUTES, RTC_PORT(0));
	min = inb(RTC_PORT(1));
	outb(RTC_HOURS, RTC_PORT(0));
	hour = inb(RTC_PORT(1));
	outb(RTC_REG_B, RTC_PORT(0));
	regb = inb(RTC_PORT(1));
	spin_unlock_irqrestore(&rtc_lock, flags);
	if (!(regb & RTC_DM_BINARY)) {
		sec = bcd2bin(sec);
		min = bcd2bin(min);
		hour = bcd2bin(hour);
	}
	pr_info("pio: CMOS RTC says %02u:%02u:%02u (register B %#x)\n",
		hour, min, sec, regb);
}

static void hpet_mmio(void)
{
	struct resource *r;
	void __iomem *hpet;
	u64 id, c1, c2, period_fs;
	u8 head[8];

	r = request_mem_region(HPET_PHYS, HPET_LEN, "svc-hpet");
	pr_info("pio: request_mem_region(%#lx) %s\n", HPET_PHYS,
		r ? "granted" : "refused (busy)");
	if (r)
		release_mem_region(HPET_PHYS, HPET_LEN);

	hpet = ioremap(HPET_PHYS, HPET_LEN);	/* uncached kernel mapping */
	if (!hpet)
		return;
	id = readq(hpet + HPET_ID);
	period_fs = id >> 32;
	pr_info("pio: HPET id %#llx: vendor %#llx, %llu timers, "
		"period %llu fs (%llu Hz), enabled %u\n",
		id, (id >> 16) & 0xffff, ((id >> 8) & 0x1f) + 1, period_fs,
		1000000000000000ULL / period_fs, readl(hpet + HPET_CFG) & 1);
	c1 = readq(hpet + HPET_COUNTER);
	udelay(1000);
	c2 = readq(hpet + HPET_COUNTER);
	pr_info("pio: HPET counter advanced %llu ticks in udelay(1000) = %llu us\n",
		c2 - c1, (c2 - c1) * period_fs / 1000000000ULL);
	memcpy_fromio(head, hpet, sizeof(head));	/* byte-wise copy */
	pr_info("pio: memcpy_fromio: %8ph\n", head);
	iounmap(hpet);
}

static int __init pio_init(void)
{
	port_io();
	cmos_rtc();
	hpet_mmio();
	return 0;
}

static void __exit pio_exit(void)
{
	if (pio_res)
		release_region(TESTDEV_PORT, TESTDEV_LEN);
}

module_init(pio_init);
module_exit(pio_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Port I/O and MMIO on QEMU pc-testdev, CMOS and HPET");
