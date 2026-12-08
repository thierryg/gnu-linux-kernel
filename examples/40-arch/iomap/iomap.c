// SPDX-License-Identifier: GPL-2.0
/*
 * iomap.c - I/O memory: request_mem_region(), ioremap(), readl()/readq(),
 * memcpy_fromio() (Part IV, "mapping I/O memory").
 *
 * Target: the x86 HPET (High Precision Event Timer), whose registers sit at
 * a fixed physical address (0xfed00000 on PCs and in QEMU). The region is
 * a module parameter, as the original course recommends for I/O ranges.
 * The module only READS registers: capabilities, configuration and the
 * free-running main counter.
 */
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/io.h>
#include <linux/ioport.h>
#include <linux/delay.h>
#include <linux/ktime.h>

static unsigned long phys = 0xfed00000;
module_param(phys, ulong, 0444);
MODULE_PARM_DESC(phys, "physical address of the HPET block");

#define HPET_LEN	0x400
#define HPET_CAP	0x000	/* General Capabilities and ID (64 bit) */
#define HPET_CFG	0x010	/* General Configuration */
#define HPET_COUNTER	0x0f0	/* Main Counter Value */

static int __init iomap_init(void)
{
	struct resource *res;
	void __iomem *base;
	u32 cap_lo, period_fs, cfg, c0, c1;
	u8 raw[16];
	ktime_t t0, t1;
	u64 hz;

	/* 1. Claim the range: fails if a driver already owns it. */
	res = request_mem_region(phys, HPET_LEN, "iomap-demo");
	pr_info("iomap: request_mem_region(%#lx, %#x) = %s\n", phys, HPET_LEN,
		res ? "granted" : "busy (already claimed, see /proc/iomem)");

	/* 2. Map it (uncached) into the kernel virtual address space. */
	base = ioremap(phys, HPET_LEN);
	if (!base) {
		if (res)
			release_mem_region(phys, HPET_LEN);
		return -ENOMEM;
	}
	pr_info("iomap: ioremap(%#lx) = %px\n", phys, base);

	/* 3. Accessors: never dereference an __iomem pointer directly. */
	cap_lo = readl(base + HPET_CAP);
	period_fs = readl(base + HPET_CAP + 4);
	cfg = readl(base + HPET_CFG);
	pr_info("iomap: CAP: rev %u, %u timers, %s counter, vendor %#06x\n",
		cap_lo & 0xff, ((cap_lo >> 8) & 0x1f) + 1,
		cap_lo & BIT(13) ? "64-bit" : "32-bit", cap_lo >> 16);
	pr_info("iomap: period %u fs -> %llu Hz, CFG enable=%u legacy=%u\n",
		period_fs, 1000000000000000ULL / period_fs, cfg & 1,
		(cfg >> 1) & 1);

	memcpy_fromio(raw, base, sizeof(raw));
	pr_info("iomap: memcpy_fromio first 16 bytes: %*ph\n",
		(int)sizeof(raw), raw);

	/* 4. Two reads of the main counter around a 1 ms delay. */
	t0 = ktime_get();
	c0 = readl(base + HPET_COUNTER);
	mdelay(1);
	c1 = readl(base + HPET_COUNTER);
	t1 = ktime_get();
	hz = div64_u64((u64)(c1 - c0) * NSEC_PER_SEC, ktime_to_ns(t1 - t0));
	pr_info("iomap: counter %u -> %u (+%u ticks in %lld ns, ~%llu Hz)\n",
		c0, c1, c1 - c0, ktime_to_ns(t1 - t0), hz);

	iounmap(base);
	if (res)
		release_mem_region(phys, HPET_LEN);
	return 0;
}

static void __exit iomap_exit(void)
{
	pr_info("iomap: unloaded\n");
}

module_init(iomap_init);
module_exit(iomap_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("ioremap/readl demo on the HPET registers");
