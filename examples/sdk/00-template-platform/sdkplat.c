// SPDX-License-Identifier: GPL-2.0
/*
 * sdkplat.c - SDK template: a platform driver for a memory-mapped peripheral
 * with one interrupt line, the shape of most SoC drivers (and of many ACPI
 * ones on x86).
 *
 * The peripheral is a "sampler": when CTRL.EN is set it produces one sample
 * every PERIOD milliseconds, sets STATUS.DRDY and, if CTRL.IRQ_EN is set,
 * raises its interrupt. The register map:
 *
 *   0x00 ID      ro  0x53444b50 ("SDKP")
 *   0x04 CTRL    rw  bit 0 EN, bit 1 IRQ_EN
 *   0x08 STATUS  rw1c bit 0 DRDY (write 1 to clear)
 *   0x0c DATA    ro  last sample (a counter)
 *   0x10 PERIOD  rw  sampling period in ms (1..1000)
 *
 * No such hardware exists on a PC, so the section "simulated hardware" below
 * implements the registers in RAM, and the device's interrupt is a simulated
 * interrupt line (kernel/irq/irq_sim.c) created by sdkplat_board.c, which also
 * declares the platform device (what a device tree or ACPI table does on a
 * real machine). The driver itself only talks to the device through a regmap
 * and a Linux IRQ number: to drive real hardware, replace sdkplat_hw_init()
 * by devm_platform_ioremap_resource() + devm_regmap_init_mmio() (see the
 * comment in sdkplat_probe()) and delete the simulation.
 *
 * What the template shows:
 *   - matching: OF compatible, ACPI ID and platform name tables, all with
 *     MODULE_DEVICE_TABLE() so udev autoloads the module;
 *   - firmware properties read with device_property_*() (DT, ACPI _DSD and
 *     software nodes through the same call);
 *   - managed resources (devm_*) only, so remove() needs no code and every
 *     error path of probe() unwinds by itself;
 *   - a threaded interrupt handler, a wait queue, and the locking rules;
 *   - regmap with a register cache, its debugfs view, cache-only mode while
 *     suspended and regcache_sync() at resume;
 *   - runtime PM with autosuspend + system sleep through the same callbacks;
 *   - sysfs attributes created by the driver core (dev_groups), a private
 *     debugfs file, a module parameter.
 */
#include <linux/bits.h>
#include <linux/debugfs.h>
#include <linux/hrtimer.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/property.h>
#include <linux/regmap.h>
#include <linux/seq_file.h>
#include <linux/sysfs.h>
#include <linux/wait.h>

#define SDKPLAT_REG_ID		0x00
#define SDKPLAT_REG_CTRL	0x04
#define SDKPLAT_REG_STATUS	0x08
#define SDKPLAT_REG_DATA	0x0c
#define SDKPLAT_REG_PERIOD	0x10
#define SDKPLAT_NREGS		5

#define SDKPLAT_CTRL_EN		BIT(0)
#define SDKPLAT_CTRL_IRQ_EN	BIT(1)
#define SDKPLAT_STATUS_DRDY	BIT(0)
#define SDKPLAT_ID_VALUE	0x53444b50	/* "SDKP" */

#define SDKPLAT_AUTOSUSPEND_MS	200

/* A module parameter: the default period when the firmware gives none. */
static unsigned int default_period_ms = 20;
module_param(default_period_ms, uint, 0644);
MODULE_PARM_DESC(default_period_ms, "sampling period when no 'period-ms' property (ms)");

/* ---------------------------------------------------------------------------
 * Simulated hardware. A real driver has none of this: the registers are
 * behind an ioremap()ed window and the interrupt is wired by the board.
 * -------------------------------------------------------------------------
 */
struct sdkplat_hw {
	spinlock_t lock;		/* protects regs[]; taken in hrtimer context */
	u32 regs[SDKPLAT_NREGS];
	struct hrtimer timer;		/* the sampling "clock" */
	int irq;			/* the line the device raises */
};

static enum hrtimer_restart sdkplat_hw_tick(struct hrtimer *t)
{
	struct sdkplat_hw *hw = container_of(t, struct sdkplat_hw, timer);
	bool raise = false, run;
	unsigned long flags;
	u32 period;

	spin_lock_irqsave(&hw->lock, flags);
	run = hw->regs[SDKPLAT_REG_CTRL / 4] & SDKPLAT_CTRL_EN;
	if (run) {
		hw->regs[SDKPLAT_REG_DATA / 4]++;
		hw->regs[SDKPLAT_REG_STATUS / 4] |= SDKPLAT_STATUS_DRDY;
		raise = hw->regs[SDKPLAT_REG_CTRL / 4] & SDKPLAT_CTRL_IRQ_EN;
	}
	period = hw->regs[SDKPLAT_REG_PERIOD / 4];
	spin_unlock_irqrestore(&hw->lock, flags);

	/* The simulated line: mark the interrupt pending, as a wire would. */
	if (raise)
		irq_set_irqchip_state(hw->irq, IRQCHIP_STATE_PENDING, true);
	if (!run)
		return HRTIMER_NORESTART;
	hrtimer_forward_now(t, ms_to_ktime(period));
	return HRTIMER_RESTART;
}

/* regmap "bus" callbacks: called by regmap with its own lock held. */
static int sdkplat_hw_read(void *ctx, unsigned int reg, unsigned int *val)
{
	struct sdkplat_hw *hw = ctx;
	unsigned long flags;

	spin_lock_irqsave(&hw->lock, flags);
	*val = hw->regs[reg / 4];
	spin_unlock_irqrestore(&hw->lock, flags);
	return 0;
}

static int sdkplat_hw_write(void *ctx, unsigned int reg, unsigned int val)
{
	struct sdkplat_hw *hw = ctx;
	unsigned long flags;
	bool start = false;

	spin_lock_irqsave(&hw->lock, flags);
	switch (reg) {
	case SDKPLAT_REG_STATUS:			/* write 1 to clear */
		hw->regs[reg / 4] &= ~val;
		break;
	case SDKPLAT_REG_CTRL:
		start = (val & SDKPLAT_CTRL_EN) &&
			!(hw->regs[reg / 4] & SDKPLAT_CTRL_EN);
		hw->regs[reg / 4] = val;
		break;
	default:
		hw->regs[reg / 4] = val;
	}
	spin_unlock_irqrestore(&hw->lock, flags);
	if (start)
		hrtimer_start(&hw->timer,
			      ms_to_ktime(hw->regs[SDKPLAT_REG_PERIOD / 4]),
			      HRTIMER_MODE_REL);
	return 0;
}

static void sdkplat_hw_cancel(void *data)
{
	struct sdkplat_hw *hw = data;

	hrtimer_cancel(&hw->timer);
}

static struct sdkplat_hw *sdkplat_hw_init(struct device *dev, int irq)
{
	struct sdkplat_hw *hw;

	hw = devm_kzalloc(dev, sizeof(*hw), GFP_KERNEL);
	if (!hw)
		return ERR_PTR(-ENOMEM);
	spin_lock_init(&hw->lock);
	hw->regs[SDKPLAT_REG_ID / 4] = SDKPLAT_ID_VALUE;
	hw->regs[SDKPLAT_REG_PERIOD / 4] = 10;		/* reset value */
	hw->irq = irq;
	hrtimer_setup(&hw->timer, sdkplat_hw_tick, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	if (devm_add_action_or_reset(dev, sdkplat_hw_cancel, hw))
		return ERR_PTR(-ENOMEM);
	return hw;
}

/* ---------------------------------------------------------------------------
 * The driver.
 * -------------------------------------------------------------------------
 */
struct sdkplat {
	struct device *dev;
	struct regmap *map;	/* regmap serializes register accesses itself */
	int irq;
	const char *label;
	/*
	 * Written by the IRQ thread, read by sysfs readers. 'seq' counts samples;
	 * readers sleep on 'wait' until it changes. A spinlock is enough: no
	 * sleeping while holding it, and the IRQ thread is process context.
	 */
	spinlock_t lock;
	u32 last_sample;
	unsigned long seq;
	wait_queue_head_t wait;
	struct dentry *dbg;
};

/*
 * Threaded interrupt handler: runs in a kernel thread (irq/N-sdkplat), may
 * sleep, so it can use a regmap that takes a mutex (or a bus like I2C/SPI).
 * The line is kept masked until it returns (IRQF_ONESHOT). Return IRQ_NONE
 * when the device did not interrupt: the core detects stuck shared lines.
 */
static irqreturn_t sdkplat_irq_thread(int irq, void *data)
{
	struct sdkplat *p = data;
	unsigned int status, sample;
	int ret;

	ret = regmap_read(p->map, SDKPLAT_REG_STATUS, &status);
	if (ret || !(status & SDKPLAT_STATUS_DRDY))
		return IRQ_NONE;
	regmap_read(p->map, SDKPLAT_REG_DATA, &sample);
	regmap_write(p->map, SDKPLAT_REG_STATUS, SDKPLAT_STATUS_DRDY);	/* ack */

	spin_lock(&p->lock);
	p->last_sample = sample;
	p->seq++;
	spin_unlock(&p->lock);
	wake_up_interruptible(&p->wait);
	return IRQ_HANDLED;
}

/* Wait for the next sample: power up, enable, sleep until the IRQ thread runs. */
static int sdkplat_get_sample(struct sdkplat *p, u32 *val)
{
	unsigned long seq;
	long t;
	int ret;

	ret = pm_runtime_resume_and_get(p->dev);	/* resumes if suspended */
	if (ret)
		return ret;
	spin_lock_irq(&p->lock);
	seq = p->seq;
	spin_unlock_irq(&p->lock);
	ret = regmap_set_bits(p->map, SDKPLAT_REG_CTRL,
			      SDKPLAT_CTRL_EN | SDKPLAT_CTRL_IRQ_EN);
	if (ret)
		goto out;
	t = wait_event_interruptible_timeout(p->wait, READ_ONCE(p->seq) != seq,
					     msecs_to_jiffies(2000));
	if (t == 0)
		ret = -ETIMEDOUT;
	else if (t < 0)
		ret = t;		/* -ERESTARTSYS: a signal */
	spin_lock_irq(&p->lock);
	*val = p->last_sample;
	spin_unlock_irq(&p->lock);
out:
	/* Drop the reference; the device suspends after the autosuspend delay. */
	pm_runtime_mark_last_busy(p->dev);
	pm_runtime_put_autosuspend(p->dev);
	return ret;
}

/*
 * sysfs attributes, in /sys/bus/platform/devices/<dev>/. show()/store() run
 * in process context (the reader's/writer's), may sleep, and must use
 * sysfs_emit(). One value per file.
 */
static ssize_t sample_show(struct device *dev, struct device_attribute *attr,
			   char *buf)
{
	struct sdkplat *p = dev_get_drvdata(dev);
	u32 v;
	int ret;

	ret = sdkplat_get_sample(p, &v);
	return ret ? ret : sysfs_emit(buf, "%u\n", v);
}
static DEVICE_ATTR_RO(sample);

static ssize_t period_ms_show(struct device *dev, struct device_attribute *attr,
			      char *buf)
{
	struct sdkplat *p = dev_get_drvdata(dev);
	unsigned int v;
	int ret;

	/* PERIOD is cached: this works even while the device is suspended. */
	ret = regmap_read(p->map, SDKPLAT_REG_PERIOD, &v);
	return ret ? ret : sysfs_emit(buf, "%u\n", v);
}

static ssize_t period_ms_store(struct device *dev, struct device_attribute *attr,
			       const char *buf, size_t count)
{
	struct sdkplat *p = dev_get_drvdata(dev);
	unsigned int v;
	int ret;

	ret = kstrtouint(buf, 0, &v);
	if (ret)
		return ret;
	if (v < 1 || v > 1000)
		return -EINVAL;
	/* Suspended: the write goes to the cache and reaches the device at resume. */
	ret = regmap_write(p->map, SDKPLAT_REG_PERIOD, v);
	return ret ? ret : count;
}
static DEVICE_ATTR_RW(period_ms);

static ssize_t irq_count_show(struct device *dev, struct device_attribute *attr,
			      char *buf)
{
	struct sdkplat *p = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%lu\n", READ_ONCE(p->seq));
}
static DEVICE_ATTR_RO(irq_count);

static ssize_t label_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct sdkplat *p = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%s\n", p->label);
}
static DEVICE_ATTR_RO(label);

static struct attribute *sdkplat_attrs[] = {
	&dev_attr_sample.attr,
	&dev_attr_period_ms.attr,
	&dev_attr_irq_count.attr,
	&dev_attr_label.attr,
	NULL
};
ATTRIBUTE_GROUPS(sdkplat);	/* defines sdkplat_groups for .dev_groups */

/* debugfs: free-form state for developers (no ABI guarantee, unlike sysfs). */
static int sdkplat_state_show(struct seq_file *s, void *unused)
{
	struct sdkplat *p = s->private;

	seq_printf(s, "label:     %s\nirq:       %d\nsamples:   %lu\nlast:      %u\n",
		   p->label, p->irq, READ_ONCE(p->seq), READ_ONCE(p->last_sample));
	seq_printf(s, "runtime:   %s\n",
		   pm_runtime_suspended(p->dev) ? "suspended" : "active");
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(sdkplat_state);

static void sdkplat_debugfs_remove(void *data)
{
	debugfs_remove_recursive(data);
}

static bool sdkplat_volatile_reg(struct device *dev, unsigned int reg)
{
	/* Registers the hardware changes by itself are never cached. */
	return reg == SDKPLAT_REG_STATUS || reg == SDKPLAT_REG_DATA;
}

static bool sdkplat_writeable_reg(struct device *dev, unsigned int reg)
{
	return reg == SDKPLAT_REG_CTRL || reg == SDKPLAT_REG_STATUS ||
	       reg == SDKPLAT_REG_PERIOD;
}

static const struct regmap_config sdkplat_regmap_config = {
	.reg_bits = 32,
	.val_bits = 32,
	.reg_stride = 4,
	.max_register = SDKPLAT_REG_PERIOD,
	.volatile_reg = sdkplat_volatile_reg,
	.writeable_reg = sdkplat_writeable_reg,
	.cache_type = REGCACHE_MAPLE,	/* REGCACHE_RBTREE before 6.4 */
	.reg_read = sdkplat_hw_read,	/* simulation only: see probe() */
	.reg_write = sdkplat_hw_write,
};

/*
 * probe(): called by the driver core when a device matches (at driver
 * registration, at device creation, or on a manual bind). Process context,
 * may sleep, device lock held. Returning -EPROBE_DEFER asks to be called again
 * later (a clock, regulator, GPIO... is not ready): use dev_err_probe(), which
 * records the reason in /sys/kernel/debug/devices_deferred instead of logging.
 */
static int sdkplat_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct sdkplat_hw *hw;
	struct sdkplat *p;
	unsigned int id;
	u32 period;
	int ret;

	p = devm_kzalloc(dev, sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;
	p->dev = dev;
	spin_lock_init(&p->lock);
	init_waitqueue_head(&p->wait);

	/* Firmware description: DT/ACPI/software node, same call for all. */
	if (device_property_read_string(dev, "label", &p->label))
		p->label = dev_name(dev);
	if (device_property_read_u32(dev, "period-ms", &period))
		period = default_period_ms;

	p->irq = platform_get_irq(pdev, 0);	/* logs an error itself */
	if (p->irq < 0)
		return p->irq;

	/*
	 * Real hardware:
	 *	base = devm_platform_ioremap_resource(pdev, 0);
	 *	if (IS_ERR(base))
	 *		return PTR_ERR(base);
	 *	p->map = devm_regmap_init_mmio(dev, base, &config);
	 * (and remove .reg_read/.reg_write from the config).
	 */
	hw = sdkplat_hw_init(dev, p->irq);
	if (IS_ERR(hw))
		return PTR_ERR(hw);
	p->map = devm_regmap_init(dev, NULL, hw, &sdkplat_regmap_config);
	if (IS_ERR(p->map))
		return dev_err_probe(dev, PTR_ERR(p->map), "regmap init failed\n");

	/* Never trust the firmware: check that the right device answers. */
	ret = regmap_read(p->map, SDKPLAT_REG_ID, &id);
	if (ret)
		return ret;
	if (id != SDKPLAT_ID_VALUE)
		return dev_err_probe(dev, -ENODEV, "bad ID 0x%08x\n", id);

	/* Put the device in a known state BEFORE requesting the interrupt. */
	regmap_write(p->map, SDKPLAT_REG_CTRL, 0);
	regmap_write(p->map, SDKPLAT_REG_STATUS, SDKPLAT_STATUS_DRDY);
	regmap_write(p->map, SDKPLAT_REG_PERIOD, period);

	/*
	 * NULL primary handler + IRQF_ONESHOT: the core masks the line and wakes
	 * the thread. A device with a cheap status register would add a primary
	 * handler that checks it and returns IRQ_WAKE_THREAD.
	 */
	ret = devm_request_threaded_irq(dev, p->irq, NULL, sdkplat_irq_thread,
					IRQF_ONESHOT, dev_name(dev), p);
	if (ret)
		return dev_err_probe(dev, ret, "cannot request IRQ %d\n", p->irq);

	platform_set_drvdata(pdev, p);

	/*
	 * Runtime PM: the device is powered now (set_active), keep it so until
	 * the end of probe (get_noresume), then let it autosuspend. devm_ undoes
	 * the enable and the autosuspend setting at unbind.
	 */
	pm_runtime_set_autosuspend_delay(dev, SDKPLAT_AUTOSUSPEND_MS);
	pm_runtime_use_autosuspend(dev);
	pm_runtime_get_noresume(dev);
	ret = pm_runtime_set_active(dev);
	if (ret)
		return ret;
	ret = devm_pm_runtime_enable(dev);
	if (ret)
		return ret;

	p->dbg = debugfs_create_dir(dev_name(dev), NULL);
	debugfs_create_file("state", 0444, p->dbg, p, &sdkplat_state_fops);
	ret = devm_add_action_or_reset(dev, sdkplat_debugfs_remove, p->dbg);
	if (ret)
		goto put;

	dev_info(dev, "%s: period %u ms, irq %d\n", p->label, period, p->irq);
put:
	pm_runtime_put_autosuspend(dev);
	return ret;
}

/*
 * remove(): nothing to do, devm_ releases everything in reverse order (debugfs,
 * runtime PM, IRQ, regmap, timer, memory). It is shown because a driver
 * with non-managed resources would release them here. The driver core has
 * resumed the device (pm_runtime_get_sync) before calling it.
 */
static void sdkplat_remove(struct platform_device *pdev)
{
	struct sdkplat *p = platform_get_drvdata(pdev);

	regmap_write(p->map, SDKPLAT_REG_CTRL, 0);	/* quiesce the device */
	dev_dbg(&pdev->dev, "removed\n");
}

/*
 * Runtime PM callbacks (process context, may sleep). Suspend: stop the
 * device and switch regmap to cache-only, so register writes made while
 * suspended (period_ms) are kept in the cache. Resume: write the cache back.
 * DEFINE_RUNTIME_DEV_PM_OPS() also uses them for system sleep through
 * pm_runtime_force_suspend()/pm_runtime_force_resume().
 */
static int sdkplat_runtime_suspend(struct device *dev)
{
	struct sdkplat *p = dev_get_drvdata(dev);

	regmap_clear_bits(p->map, SDKPLAT_REG_CTRL,
			  SDKPLAT_CTRL_EN | SDKPLAT_CTRL_IRQ_EN);
	regcache_cache_only(p->map, true);
	regcache_mark_dirty(p->map);	/* a real device may lose its state */
	dev_dbg(dev, "runtime suspend\n");
	return 0;
}

static int sdkplat_runtime_resume(struct device *dev)
{
	struct sdkplat *p = dev_get_drvdata(dev);

	regcache_cache_only(p->map, false);
	dev_dbg(dev, "runtime resume\n");
	return regcache_sync(p->map);
}

static DEFINE_RUNTIME_DEV_PM_OPS(sdkplat_pm_ops, sdkplat_runtime_suspend,
				 sdkplat_runtime_resume, NULL);

/* Device tree: compatible = "example,sdkplat"; ("vendor,device"). */
static const struct of_device_id sdkplat_of_match[] = {
	{ .compatible = "example,sdkplat" },
	{ }
};
MODULE_DEVICE_TABLE(of, sdkplat_of_match);

/* ACPI: _HID "XMPL0001" (a real vendor uses its own registered prefix). */
static const struct acpi_device_id sdkplat_acpi_match[] = {
	{ "XMPL0001" },
	{ }
};
MODULE_DEVICE_TABLE(acpi, sdkplat_acpi_match);

/* Board code / MFD cells / software-created devices: match by name. */
static const struct platform_device_id sdkplat_id_table[] = {
	{ "sdkplat" },
	{ }
};
MODULE_DEVICE_TABLE(platform, sdkplat_id_table);

static struct platform_driver sdkplat_driver = {
	.probe = sdkplat_probe,
	.remove = sdkplat_remove,	/* returns void since 6.11 */
	.id_table = sdkplat_id_table,
	.driver = {
		.name = "sdkplat",
		.of_match_table = sdkplat_of_match,
		.acpi_match_table = sdkplat_acpi_match,
		.dev_groups = sdkplat_groups,	/* created before the uevent */
		.pm = pm_ptr(&sdkplat_pm_ops),
		.probe_type = PROBE_PREFER_ASYNCHRONOUS,
	},
};

/* module_init/module_exit that only register/unregister the driver. */
module_platform_driver(sdkplat_driver);

MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("SDK template: platform driver with regmap, IRQ and runtime PM");
MODULE_LICENSE("GPL");
