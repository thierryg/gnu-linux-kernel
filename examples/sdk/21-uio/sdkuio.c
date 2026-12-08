// SPDX-License-Identifier: GPL-2.0
/*
 * sdkuio.c - SDK template: the kernel half of a UIO (user-space I/O) driver.
 *
 * With UIO the driver lives in user space: the kernel stub only
 *   - describes the device memory regions (struct uio_mem) that user space
 *     mmap()s through /dev/uioN (region i at offset i * PAGE_SIZE),
 *   - handles the interrupt in the kernel (it must at least silence it) and
 *     counts it: user space read()s /dev/uioN, which blocks until the next
 *     interrupt and returns the 32-bit event count,
 *   - optionally provides irqcontrol(): user space write()s 1/0 to /dev/uioN
 *     to unmask/mask the interrupt.
 *
 * The device here is virtual: a faux device (struct faux_device, 6.14+: the
 * bus for devices that have no resources and no real bus) with two regions,
 * a register page (UIO_MEM_LOGICAL, kmalloc memory) and a 64 KiB buffer
 * (UIO_MEM_VIRTUAL, vmalloc memory), and an "interrupt" produced by an
 * hrtimer (UIO_IRQ_CUSTOM: no Linux IRQ number, the driver calls
 * uio_event_notify() itself). Each tick writes a sequence number and a
 * timestamp into the registers, fills the buffer, and, if the interrupt is
 * unmasked, notifies and masks it again: exactly the level-triggered
 * "mask in the kernel, unmask from user space" protocol of uio_pci_generic.
 *
 * A real UIO driver passes a physical MMIO range (UIO_MEM_PHYS) and a real
 * IRQ number with a handler that masks the device's interrupt.
 */
#include <linux/device/faux.h>
#include <linux/hrtimer.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/uio_driver.h>
#include <linux/vmalloc.h>

#define SDKUIO_BUF_SIZE		(64 * 1024)

static unsigned int period_ms = 50;
module_param(period_ms, uint, 0444);
MODULE_PARM_DESC(period_ms, "event period in ms");

/* Register page layout (as seen by user space, little endian u32). */
struct sdkuio_regs {
	u32 seq;		/* incremented at every tick */
	u32 irq_enabled;	/* mirror of the mask, for the user */
	u64 timestamp_ns;	/* ktime_get_ns() of the last tick */
	u32 buf_fill;		/* byte value written in the whole buffer */
};

struct sdkuio {
	struct uio_info info;
	struct sdkuio_regs *regs;	/* page 0 */
	u8 *buf;			/* region 1 */
	struct hrtimer timer;
	spinlock_t lock;		/* protects irq_on against the timer */
	bool irq_on;
};

static struct faux_device *sdkuio_fdev;

static enum hrtimer_restart sdkuio_tick(struct hrtimer *t)
{
	struct sdkuio *u = container_of(t, struct sdkuio, timer);
	bool notify;

	u->regs->seq++;
	u->regs->timestamp_ns = ktime_get_ns();
	u->regs->buf_fill = u->regs->seq & 0xff;
	memset(u->buf, u->regs->buf_fill, SDKUIO_BUF_SIZE);

	spin_lock(&u->lock);
	notify = u->irq_on;
	u->irq_on = false;		/* "level" interrupt: masked until re-enabled */
	u->regs->irq_enabled = 0;
	spin_unlock(&u->lock);
	if (notify)
		uio_event_notify(&u->info);	/* wakes read()/poll() on /dev/uioN */
	hrtimer_forward_now(t, ms_to_ktime(period_ms));
	return HRTIMER_RESTART;
}

/* write() of a s32 to /dev/uioN: 1 = unmask, 0 = mask. Process context. */
static int sdkuio_irqcontrol(struct uio_info *info, s32 on)
{
	struct sdkuio *u = info->priv;

	spin_lock_bh(&u->lock);		/* the timer runs in softirq context */
	u->irq_on = on;
	u->regs->irq_enabled = on;
	spin_unlock_bh(&u->lock);
	return 0;
}

static void sdkuio_free(void *data)
{
	struct sdkuio *u = data;

	vfree(u->buf);
	free_page((unsigned long)u->regs);
}

static void sdkuio_stop(void *data)
{
	struct sdkuio *u = data;

	hrtimer_cancel(&u->timer);
}

/* faux_device_ops.probe: called synchronously by faux_device_create(). */
static int sdkuio_probe(struct faux_device *fdev)
{
	struct device *dev = &fdev->dev;
	struct sdkuio *u;
	int ret;

	u = devm_kzalloc(dev, sizeof(*u), GFP_KERNEL);
	if (!u)
		return -ENOMEM;
	spin_lock_init(&u->lock);
	/* mmap()able memory must be page aligned: a whole page, a vmalloc area. */
	u->regs = (void *)get_zeroed_page(GFP_KERNEL);
	u->buf = vmalloc_user(SDKUIO_BUF_SIZE);
	hrtimer_setup(&u->timer, sdkuio_tick, CLOCK_MONOTONIC, HRTIMER_MODE_REL_SOFT);
	ret = devm_add_action_or_reset(dev, sdkuio_free, u);
	if (ret)
		return ret;
	if (!u->regs || !u->buf)
		return -ENOMEM;

	u->info.name = "sdkuio";
	u->info.version = "1.0";
	u->info.mem[0].name = "registers";
	u->info.mem[0].addr = (phys_addr_t)(uintptr_t)u->regs;
	u->info.mem[0].size = PAGE_SIZE;
	u->info.mem[0].memtype = UIO_MEM_LOGICAL;
	u->info.mem[1].name = "buffer";
	u->info.mem[1].addr = (phys_addr_t)(uintptr_t)u->buf;
	u->info.mem[1].size = SDKUIO_BUF_SIZE;
	u->info.mem[1].memtype = UIO_MEM_VIRTUAL;
	u->info.irq = UIO_IRQ_CUSTOM;
	u->info.irqcontrol = sdkuio_irqcontrol;
	u->info.priv = u;

	/* Creates /dev/uioN and /sys/class/uio/uioN/{name,version,maps/...}. */
	ret = devm_uio_register_device(dev, &u->info);
	if (ret)
		return dev_err_probe(dev, ret, "uio registration failed\n");
	/*
	 * devm actions run in reverse order: this one (stop the "interrupt")
	 * runs before the UIO device is unregistered, which runs before the
	 * memory is freed. Never notify an unregistered uio_info.
	 */
	ret = devm_add_action_or_reset(dev, sdkuio_stop, u);
	if (ret)
		return ret;
	hrtimer_start(&u->timer, ms_to_ktime(period_ms), HRTIMER_MODE_REL_SOFT);
	dev_info(dev, "uio device ready, event every %u ms\n", period_ms);
	return 0;
}

static const struct faux_device_ops sdkuio_ops = {
	.probe = sdkuio_probe,
};

static int __init sdkuio_init(void)
{
	if (!period_ms)
		return -EINVAL;
	/* /sys/devices/faux/sdkuio; NULL if the probe failed. */
	sdkuio_fdev = faux_device_create("sdkuio", NULL, &sdkuio_ops);
	return sdkuio_fdev ? 0 : -ENODEV;
}

static void __exit sdkuio_exit(void)
{
	faux_device_destroy(sdkuio_fdev);	/* devm actions run here */
}

module_init(sdkuio_init);
module_exit(sdkuio_exit);
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("SDK template: UIO kernel stub with two memory maps and an event");
MODULE_LICENSE("GPL");
