// SPDX-License-Identifier: GPL-2.0
/*
 * vgpio.c - SDK template: a GPIO controller (gpio_chip provider) with its
 * own interrupt controller (irq_chip + linear irq_domain).
 *
 * The "hardware" is a bank of VGPIO_NGPIO simulated pins kept in memory:
 *   - each pin has a direction, an output latch and an external level
 *     (what the outside world drives when the pin is an input);
 *   - the external level is changed from debugfs ("inject" file), which
 *     plays the role of the wire: an edge on an input whose interrupt is
 *     unmasked and whose trigger type matches raises the pin's interrupt.
 * Interrupts are delivered from an irq_work (hard interrupt context),
 * exactly as a real chained GPIO handler would deliver them from the
 * parent interrupt: generic_handle_domain_irq(domain, hwirq).
 *
 * To turn it into a real driver: replace the vgpio_regs accesses by
 * readl()/writel() (or regmap) on the controller registers, request the
 * parent interrupt in probe and demultiplex its status register in the
 * handler, and add an of_match_table/acpi_match_table.
 */
#include <linux/bitmap.h>
#include <linux/debugfs.h>
#include <linux/gpio/driver.h>
#include <linux/irq.h>
#include <linux/irq_work.h>
#include <linux/irqdomain.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/pm.h>
#include <linux/pm_runtime.h>
#include <linux/property.h>
#include <linux/seq_file.h>
#include <linux/spinlock.h>
#include <linux/uaccess.h>

#define VGPIO_NGPIO	8

static const char *const vgpio_names[VGPIO_NGPIO] = {
	"button", "in1", "in2", "in3", "led", "out5", "out6", "out7",
};

/* The simulated register file of the controller. */
struct vgpio_regs {
	unsigned long dir_out;		/* bit set: pin is an output        */
	unsigned long out;		/* output latch                     */
	unsigned long ext;		/* level driven from outside        */
	unsigned long irq_en;		/* interrupt unmasked               */
	unsigned long irq_rise;		/* trigger on rising edge           */
	unsigned long irq_fall;		/* trigger on falling edge          */
	unsigned long pending;		/* latched, not yet delivered       */
};

struct vgpio {
	struct gpio_chip gc;
	struct irq_domain *domain;
	struct irq_work irq_work;	/* delivers pending interrupts      */
	/*
	 * raw_spinlock_t, not spinlock_t: the irq_chip callbacks run with the
	 * irq descriptor's raw lock held, and gpio get/set may be called from
	 * hard interrupt context (can_sleep = false), even on PREEMPT_RT.
	 */
	raw_spinlock_t lock;
	struct vgpio_regs regs;
	struct vgpio_regs saved;	/* context saved across suspend     */
	unsigned long irq_count;	/* statistics for debugfs           */
	struct dentry *dbg;
};

/* ------------------------------------------------------------------ */
/* gpio_chip callbacks                                                 */
/* ------------------------------------------------------------------ */

/*
 * A line is being requested (gpiod_get(), cdev request, sysfs export):
 * power the controller up. Runs in sleepable context.
 */
static int vgpio_request(struct gpio_chip *gc, unsigned int offset)
{
	return pm_runtime_resume_and_get(gc->parent);
}

/* The line is released: allow autosuspend after the delay. */
static void vgpio_free(struct gpio_chip *gc, unsigned int offset)
{
	pm_runtime_mark_last_busy(gc->parent);
	pm_runtime_put_autosuspend(gc->parent);
}

/* Report the current direction: GPIO_LINE_DIRECTION_IN or _OUT. */
static int vgpio_get_direction(struct gpio_chip *gc, unsigned int offset)
{
	struct vgpio *vg = gpiochip_get_data(gc);

	return test_bit(offset, &vg->regs.dir_out) ?
		GPIO_LINE_DIRECTION_OUT : GPIO_LINE_DIRECTION_IN;
}

/* Switch a pin to input. Called by gpiod_direction_input(). */
static int vgpio_direction_input(struct gpio_chip *gc, unsigned int offset)
{
	struct vgpio *vg = gpiochip_get_data(gc);
	unsigned long flags;

	raw_spin_lock_irqsave(&vg->lock, flags);
	__clear_bit(offset, &vg->regs.dir_out);
	raw_spin_unlock_irqrestore(&vg->lock, flags);
	return 0;
}

/*
 * Switch a pin to output with an initial value. Real hardware: write the
 * data register BEFORE the direction register to avoid a glitch.
 */
static int vgpio_direction_output(struct gpio_chip *gc, unsigned int offset,
				  int value)
{
	struct vgpio *vg = gpiochip_get_data(gc);
	unsigned long flags;

	raw_spin_lock_irqsave(&vg->lock, flags);
	__assign_bit(offset, &vg->regs.out, value);
	__set_bit(offset, &vg->regs.dir_out);
	raw_spin_unlock_irqrestore(&vg->lock, flags);
	return 0;
}

/* Read a pin: the latch for an output, the external level for an input. */
static int vgpio_get(struct gpio_chip *gc, unsigned int offset)
{
	struct vgpio *vg = gpiochip_get_data(gc);
	unsigned long flags;
	int val;

	raw_spin_lock_irqsave(&vg->lock, flags);
	if (test_bit(offset, &vg->regs.dir_out))
		val = test_bit(offset, &vg->regs.out);
	else
		val = test_bit(offset, &vg->regs.ext);
	raw_spin_unlock_irqrestore(&vg->lock, flags);
	return val;
}

/*
 * Read several pins at once (one register read on real hardware): gpiolib
 * uses it for gpiod_get_array_value() and for multi-line cdev requests.
 */
static int vgpio_get_multiple(struct gpio_chip *gc, unsigned long *mask,
			      unsigned long *bits)
{
	struct vgpio *vg = gpiochip_get_data(gc);
	unsigned long flags, val;

	raw_spin_lock_irqsave(&vg->lock, flags);
	val = (vg->regs.out & vg->regs.dir_out) |
	      (vg->regs.ext & ~vg->regs.dir_out);
	raw_spin_unlock_irqrestore(&vg->lock, flags);
	*bits = (*bits & ~*mask) | (val & *mask);
	return 0;
}

/* Drive an output. .set returns int in 7.x (void up to 6.14). */
static int vgpio_set(struct gpio_chip *gc, unsigned int offset, int value)
{
	struct vgpio *vg = gpiochip_get_data(gc);
	unsigned long flags;

	raw_spin_lock_irqsave(&vg->lock, flags);
	__assign_bit(offset, &vg->regs.out, value);
	raw_spin_unlock_irqrestore(&vg->lock, flags);
	return 0;
}

/* Drive several outputs at once (one register write on real hardware). */
static int vgpio_set_multiple(struct gpio_chip *gc, unsigned long *mask,
			      unsigned long *bits)
{
	struct vgpio *vg = gpiochip_get_data(gc);
	unsigned long flags;

	raw_spin_lock_irqsave(&vg->lock, flags);
	vg->regs.out = (vg->regs.out & ~*mask) | (*bits & *mask);
	raw_spin_unlock_irqrestore(&vg->lock, flags);
	return 0;
}

/*
 * Map a GPIO offset to a Linux interrupt number. gpiod_to_irq() and the
 * GPIO character device (edge detection) call it. The mapping is created
 * on first use and disposed of in vgpio_irq_domain_remove().
 */
static int vgpio_to_irq(struct gpio_chip *gc, unsigned int offset)
{
	struct vgpio *vg = gpiochip_get_data(gc);

	return irq_create_mapping(vg->domain, offset) ?: -ENXIO;
}

/* ------------------------------------------------------------------ */
/* irq_chip callbacks (hwirq == GPIO offset)                           */
/* ------------------------------------------------------------------ */

/* Mask: stop delivering this pin's interrupt and tell gpiolib. */
static void vgpio_irq_mask(struct irq_data *d)
{
	struct vgpio *vg = irq_data_get_irq_chip_data(d);
	irq_hw_number_t hwirq = irqd_to_hwirq(d);

	raw_spin_lock(&vg->lock);
	__clear_bit(hwirq, &vg->regs.irq_en);
	raw_spin_unlock(&vg->lock);
	gpiochip_disable_irq(&vg->gc, hwirq);
}

/* Unmask: gpiolib first (it checks the line is not an output). */
static void vgpio_irq_unmask(struct irq_data *d)
{
	struct vgpio *vg = irq_data_get_irq_chip_data(d);
	irq_hw_number_t hwirq = irqd_to_hwirq(d);

	gpiochip_enable_irq(&vg->gc, hwirq);
	raw_spin_lock(&vg->lock);
	__set_bit(hwirq, &vg->regs.irq_en);
	raw_spin_unlock(&vg->lock);
}

/* Acknowledge (handle_edge_irq calls it before the handler): clear latch. */
static void vgpio_irq_ack(struct irq_data *d)
{
	struct vgpio *vg = irq_data_get_irq_chip_data(d);

	raw_spin_lock(&vg->lock);
	__clear_bit(irqd_to_hwirq(d), &vg->regs.pending);
	raw_spin_unlock(&vg->lock);
}

/* Program the trigger. This controller only detects edges. */
static int vgpio_irq_set_type(struct irq_data *d, unsigned int type)
{
	struct vgpio *vg = irq_data_get_irq_chip_data(d);
	irq_hw_number_t hwirq = irqd_to_hwirq(d);

	if (type & IRQ_TYPE_LEVEL_MASK)
		return -EINVAL;

	raw_spin_lock(&vg->lock);
	__assign_bit(hwirq, &vg->regs.irq_rise, type & IRQ_TYPE_EDGE_RISING);
	__assign_bit(hwirq, &vg->regs.irq_fall, type & IRQ_TYPE_EDGE_FALLING);
	raw_spin_unlock(&vg->lock);
	irq_set_handler_locked(d, handle_edge_irq);
	return 0;
}

/*
 * request_irq() on one of our interrupts: lock the GPIO as "used as IRQ"
 * (it can no longer be made an output) and take a module reference.
 */
static int vgpio_irq_reqres(struct irq_data *d)
{
	struct vgpio *vg = irq_data_get_irq_chip_data(d);

	return gpiochip_reqres_irq(&vg->gc, irqd_to_hwirq(d));
}

static void vgpio_irq_relres(struct irq_data *d)
{
	struct vgpio *vg = irq_data_get_irq_chip_data(d);

	gpiochip_relres_irq(&vg->gc, irqd_to_hwirq(d));
}

/* Name shown in /proc/interrupts. */
static void vgpio_irq_print_chip(struct irq_data *d, struct seq_file *p)
{
	seq_puts(p, "vgpio");
}

/*
 * IRQCHIP_IMMUTABLE: the structure is const and shared by all instances;
 * gpiolib must not patch it (the old, now forbidden, practice).
 */
static const struct irq_chip vgpio_irq_chip = {
	.irq_ack		= vgpio_irq_ack,
	.irq_mask		= vgpio_irq_mask,
	.irq_unmask		= vgpio_irq_unmask,
	.irq_set_type		= vgpio_irq_set_type,
	.irq_request_resources	= vgpio_irq_reqres,
	.irq_release_resources	= vgpio_irq_relres,
	.irq_print_chip		= vgpio_irq_print_chip,
	.flags			= IRQCHIP_IMMUTABLE | IRQCHIP_SKIP_SET_WAKE,
};

/* irq_domain .map: called by irq_create_mapping() for each new virq. */
static int vgpio_irq_map(struct irq_domain *d, unsigned int virq,
			 irq_hw_number_t hwirq)
{
	struct vgpio *vg = d->host_data;

	irq_set_chip_data(virq, vg);
	irq_set_chip_and_handler(virq, &vgpio_irq_chip, handle_edge_irq);
	irq_set_noprobe(virq);
	return 0;
}

static void vgpio_irq_unmap(struct irq_domain *d, unsigned int virq)
{
	irq_set_chip_and_handler(virq, NULL, NULL);
	irq_set_chip_data(virq, NULL);
}

static const struct irq_domain_ops vgpio_irq_domain_ops = {
	.map	= vgpio_irq_map,
	.unmap	= vgpio_irq_unmap,
	.xlate	= irq_domain_xlate_twocell,	/* DT: <&vgpio 0 IRQ_TYPE_..> */
};

/*
 * The "parent interrupt handler". On real hardware this is a chained
 * handler reading the controller's status register; here an irq_work
 * flagged IRQ_WORK_HARD_IRQ runs in hard interrupt context, which is what
 * generic_handle_domain_irq() requires.
 */
static void vgpio_irq_work(struct irq_work *work)
{
	struct vgpio *vg = container_of(work, struct vgpio, irq_work);
	unsigned long pending, flags;
	unsigned int bit;

	raw_spin_lock_irqsave(&vg->lock, flags);
	pending = vg->regs.pending & vg->regs.irq_en;
	raw_spin_unlock_irqrestore(&vg->lock, flags);

	for_each_set_bit(bit, &pending, VGPIO_NGPIO) {
		vg->irq_count++;
		generic_handle_domain_irq(vg->domain, bit);
	}
}

/* ------------------------------------------------------------------ */
/* debugfs: the "wire" used by the tests                               */
/* ------------------------------------------------------------------ */

/* "echo 'OFFSET LEVEL' > inject": drive an input from outside. */
static ssize_t vgpio_inject_write(struct file *file, const char __user *ubuf,
				  size_t len, loff_t *ppos)
{
	struct vgpio *vg = file->private_data;
	unsigned int offset, level;
	unsigned long flags;
	bool old, fire = false;
	char buf[16];

	if (len >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, len))
		return -EFAULT;
	buf[len] = '\0';
	if (sscanf(buf, "%u %u", &offset, &level) != 2 ||
	    offset >= VGPIO_NGPIO || level > 1)
		return -EINVAL;

	raw_spin_lock_irqsave(&vg->lock, flags);
	old = test_bit(offset, &vg->regs.ext);
	__assign_bit(offset, &vg->regs.ext, level);
	if (old != level && !test_bit(offset, &vg->regs.dir_out) &&
	    test_bit(offset, &vg->regs.irq_en) &&
	    test_bit(offset, level ? &vg->regs.irq_rise : &vg->regs.irq_fall)) {
		__set_bit(offset, &vg->regs.pending);
		fire = true;
	}
	raw_spin_unlock_irqrestore(&vg->lock, flags);

	if (fire)
		irq_work_queue(&vg->irq_work);
	return len;
}

static const struct file_operations vgpio_inject_fops = {
	.owner	= THIS_MODULE,
	.open	= simple_open,
	.write	= vgpio_inject_write,
};

static int vgpio_regs_show(struct seq_file *s, void *unused)
{
	struct vgpio *vg = s->private;

	seq_printf(s, "dir_out  %02lx\nout      %02lx\next      %02lx\n",
		   vg->regs.dir_out, vg->regs.out, vg->regs.ext);
	seq_printf(s, "irq_en   %02lx\nirq_rise %02lx\nirq_fall %02lx\n",
		   vg->regs.irq_en, vg->regs.irq_rise, vg->regs.irq_fall);
	seq_printf(s, "irqs     %lu\n", vg->irq_count);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(vgpio_regs);

/* ------------------------------------------------------------------ */
/* devm actions and probe                                              */
/* ------------------------------------------------------------------ */

/* Undo irq_domain creation: dispose of the mappings, then the domain. */
static void vgpio_irq_domain_remove(void *data)
{
	struct vgpio *vg = data;
	unsigned int i;

	irq_work_sync(&vg->irq_work);	/* no delivery in flight */
	for (i = 0; i < VGPIO_NGPIO; i++)
		irq_dispose_mapping(irq_find_mapping(vg->domain, i));
	irq_domain_remove(vg->domain);
}

static void vgpio_debugfs_remove(void *data)
{
	debugfs_remove_recursive(data);
}

static int vgpio_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct gpio_chip *gc;
	struct vgpio *vg;
	u32 ngpio = VGPIO_NGPIO;
	int ret;

	/* Optional firmware property, as a DT/ACPI/swnode binding would give. */
	device_property_read_u32(dev, "ngpios", &ngpio);
	if (ngpio != VGPIO_NGPIO)
		return dev_err_probe(dev, -EINVAL, "ngpios must be %d\n",
				     VGPIO_NGPIO);

	vg = devm_kzalloc(dev, sizeof(*vg), GFP_KERNEL);
	if (!vg)
		return -ENOMEM;
	raw_spin_lock_init(&vg->lock);
	vg->irq_work = IRQ_WORK_INIT_HARD(vgpio_irq_work);
	platform_set_drvdata(pdev, vg);

	/* 1. The interrupt domain (before the gpio_chip that uses it). */
	vg->domain = irq_domain_create_linear(dev_fwnode(dev), VGPIO_NGPIO,
					      &vgpio_irq_domain_ops, vg);
	if (!vg->domain)
		return dev_err_probe(dev, -ENOMEM, "cannot create irq domain\n");
	ret = devm_add_action_or_reset(dev, vgpio_irq_domain_remove, vg);
	if (ret)
		return ret;

	/*
	 * Runtime PM before the chip is visible: start "active", suspend
	 * 100 ms after the last line is released. devm_ undoes it on unbind.
	 */
	pm_runtime_set_active(dev);
	pm_runtime_set_autosuspend_delay(dev, 100);
	pm_runtime_use_autosuspend(dev);
	ret = devm_pm_runtime_enable(dev);
	if (ret)
		return ret;

	/* 2. The gpio_chip. base = -1: dynamic numbering (mandatory today). */
	gc = &vg->gc;
	gc->label = dev_name(dev);
	gc->parent = dev;		/* also gives gc->fwnode for lookups */
	gc->owner = THIS_MODULE;
	gc->base = -1;
	gc->ngpio = VGPIO_NGPIO;
	gc->names = vgpio_names;	/* line names seen by gpioinfo */
	gc->can_sleep = false;		/* MMIO-like: callable from IRQ ctx */
	gc->request = vgpio_request;
	gc->free = vgpio_free;
	gc->get_direction = vgpio_get_direction;
	gc->direction_input = vgpio_direction_input;
	gc->direction_output = vgpio_direction_output;
	gc->get = vgpio_get;
	gc->get_multiple = vgpio_get_multiple;
	gc->set = vgpio_set;
	gc->set_multiple = vgpio_set_multiple;
	gc->to_irq = vgpio_to_irq;
	/*
	 * No .dbg_show: it would replace gpiolib's per-line listing in
	 * /sys/kernel/debug/gpio; the register dump is in our own debugfs.
	 */

	ret = devm_gpiochip_add_data(dev, gc, vg);
	if (ret)
		return dev_err_probe(dev, ret, "cannot add gpio chip\n");

	/* 3. debugfs (errors ignored on purpose: debugfs is optional). */
	vg->dbg = debugfs_create_dir(dev_name(dev), NULL);
	debugfs_create_file("inject", 0200, vg->dbg, vg, &vgpio_inject_fops);
	debugfs_create_file("regs", 0400, vg->dbg, vg, &vgpio_regs_fops);
	ret = devm_add_action_or_reset(dev, vgpio_debugfs_remove, vg->dbg);
	if (ret)
		return ret;

	dev_info(dev, "%u GPIOs, irq domain ready\n", gc->ngpio);
	/*
	 * No put here: the usage count is 0 and the driver core calls
	 * pm_request_idle() after a successful probe, which arms the
	 * autosuspend timer.
	 */
	return 0;
}

/* ------------------------------------------------------------------ */
/* Power management                                                    */
/*                                                                     */
/* Runtime PM: the controller is powered only while at least one line  */
/* is requested (gc->request/free below). System sleep reuses the same */
/* callbacks through pm_runtime_force_suspend/resume, which is what     */
/* DEFINE_RUNTIME_DEV_PM_OPS() wires up.                               */
/* ------------------------------------------------------------------ */

static int vgpio_runtime_suspend(struct device *dev)
{
	struct vgpio *vg = dev_get_drvdata(dev);
	unsigned long flags;

	raw_spin_lock_irqsave(&vg->lock, flags);
	vg->saved = vg->regs;	/* a real chip loses its registers */
	raw_spin_unlock_irqrestore(&vg->lock, flags);
	dev_dbg(dev, "runtime suspend: context saved\n");
	return 0;
}

static int vgpio_runtime_resume(struct device *dev)
{
	struct vgpio *vg = dev_get_drvdata(dev);
	unsigned long flags;

	raw_spin_lock_irqsave(&vg->lock, flags);
	vg->regs.dir_out = vg->saved.dir_out;
	vg->regs.out = vg->saved.out;
	vg->regs.irq_en = vg->saved.irq_en;
	vg->regs.irq_rise = vg->saved.irq_rise;
	vg->regs.irq_fall = vg->saved.irq_fall;
	raw_spin_unlock_irqrestore(&vg->lock, flags);
	dev_dbg(dev, "runtime resume: context restored\n");
	return 0;
}

static DEFINE_RUNTIME_DEV_PM_OPS(vgpio_pm_ops, vgpio_runtime_suspend,
				 vgpio_runtime_resume, NULL);

/* Device tree binding (compatible) and platform id for board code. */
static const struct of_device_id vgpio_of_match[] = {
	{ .compatible = "example,vgpio" },
	{ }
};
MODULE_DEVICE_TABLE(of, vgpio_of_match);

static const struct platform_device_id vgpio_id_table[] = {
	{ .name = "vgpio" },
	{ }
};
MODULE_DEVICE_TABLE(platform, vgpio_id_table);

static struct platform_driver vgpio_driver = {
	.probe		= vgpio_probe,
	.id_table	= vgpio_id_table,
	.driver		= {
		.name		= "vgpio",
		.of_match_table	= vgpio_of_match,
		.pm		= pm_ptr(&vgpio_pm_ops),
	},
};
module_platform_driver(vgpio_driver);

MODULE_DESCRIPTION("SDK template: virtual GPIO controller with irq_chip");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
