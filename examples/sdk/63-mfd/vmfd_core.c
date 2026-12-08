// SPDX-License-Identifier: GPL-2.0
/*
 * vmfd_core.c - SDK template: core driver of a multi-function device.
 *
 * A PMIC/codec/EC-like chip packs several functions behind one bus
 * address and one interrupt line. The MFD pattern splits the driver:
 *
 *   core (this file)       owns the bus access (one regmap shared by all),
 *                          the chip interrupt demultiplexer (irq_domain),
 *                          checks the chip ID, then creates one platform
 *                          device per function ("cell") with
 *                          devm_mfd_add_devices();
 *   cell drivers           vmfd_gpio.c, vmfd_led.c, vmfd_hwmon.c,
 *                          vmfd_extcon.c: ordinary platform drivers that
 *                          get the regmap with dev_get_regmap(parent) and
 *                          their interrupt with platform_get_irq().
 *
 * The chip sits on a slow bus (I2C/SPI): registers cannot be accessed from
 * atomic context. Hence (1) the irq_chip uses irq_bus_lock /
 * irq_bus_sync_unlock to write the mask register once, in sleepable
 * context, and (2) child interrupts are "nested threaded": the core's
 * threaded handler calls handle_nested_irq() and each child's thread
 * function runs in the core's thread. regmap-irq (CONFIG_REGMAP_IRQ)
 * implements exactly this generically; it is written out here so that
 * each step is visible.
 *
 * The register file is simulated (see vmfd.h); debugfs files under
 * /sys/kernel/debug/vmfd/ play the outside world: temp, vbus, gpio_in.
 */
#include <linux/debugfs.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/irqdomain.h>
#include <linux/mfd/core.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/pm.h>
#include <linux/property.h>
#include <linux/regmap.h>
#include <linux/spinlock.h>
#include <linux/uaccess.h>

#include "vmfd.h"

struct vmfd {
	struct device *dev;
	struct regmap *regmap;
	struct irq_domain *domain;
	struct mutex irq_lock;		/* irq_bus_lock: mask updates     */
	u8 irq_mask;			/* cached mask, written on unlock */
	struct mutex sim_lock;		/* serializes simulated IRQs      */
	spinlock_t hw_lock;		/* protects hw[]                  */
	u8 hw[VMFD_MAX_REG + 1];	/* the simulated chip registers   */
	u8 gpio_ext;			/* levels driven on GPIO inputs   */
	struct dentry *dbg;
};

/* ------------------------------------------------------------------ */
/* Register access ("the bus")                                         */
/* ------------------------------------------------------------------ */

static int vmfd_reg_read(void *ctx, unsigned int reg, unsigned int *val)
{
	struct vmfd *vm = ctx;

	spin_lock(&vm->hw_lock);
	if (reg == VMFD_GPIO_IN)	/* outputs read back their latch */
		*val = (vm->gpio_ext & ~vm->hw[VMFD_GPIO_DIR]) |
		       (vm->hw[VMFD_GPIO_OUT] & vm->hw[VMFD_GPIO_DIR]);
	else
		*val = vm->hw[reg];
	spin_unlock(&vm->hw_lock);
	return 0;
}

static int vmfd_reg_write(void *ctx, unsigned int reg, unsigned int val)
{
	struct vmfd *vm = ctx;

	spin_lock(&vm->hw_lock);
	if (reg == VMFD_IRQ_STATUS)
		vm->hw[reg] &= ~val;		/* write 1 to clear */
	else
		vm->hw[reg] = val;
	spin_unlock(&vm->hw_lock);
	return 0;
}

static bool vmfd_writeable_reg(struct device *dev, unsigned int reg)
{
	switch (reg) {
	case VMFD_CHIP_ID:
	case VMFD_GPIO_IN:
	case VMFD_TEMP:
	case VMFD_STATUS:
		return false;
	default:
		return true;
	}
}

/* Registers the hardware changes by itself: never served from cache. */
static bool vmfd_volatile_reg(struct device *dev, unsigned int reg)
{
	switch (reg) {
	case VMFD_GPIO_IN:
	case VMFD_TEMP:
	case VMFD_IRQ_STATUS:
	case VMFD_STATUS:
		return true;
	default:
		return false;
	}
}

static const struct regmap_config vmfd_regmap_config = {
	.name		= "vmfd",
	.reg_bits	= 8,
	.val_bits	= 8,
	.max_register	= VMFD_MAX_REG,
	.reg_read	= vmfd_reg_read,
	.reg_write	= vmfd_reg_write,
	.writeable_reg	= vmfd_writeable_reg,
	.volatile_reg	= vmfd_volatile_reg,
	.cache_type	= REGCACHE_MAPLE,	/* saves bus cycles, PM sync */
};

/* ------------------------------------------------------------------ */
/* Interrupt controller for the cells                                  */
/* ------------------------------------------------------------------ */

/* Atomic context, descriptor lock held: only touch the cached mask. */
static void vmfd_irq_mask(struct irq_data *d)
{
	struct vmfd *vm = irq_data_get_irq_chip_data(d);

	vm->irq_mask |= BIT(irqd_to_hwirq(d));
}

static void vmfd_irq_unmask(struct irq_data *d)
{
	struct vmfd *vm = irq_data_get_irq_chip_data(d);

	vm->irq_mask &= ~BIT(irqd_to_hwirq(d));
}

/* Called (sleepable) before request/enable/disable/free on our IRQs. */
static void vmfd_irq_bus_lock(struct irq_data *d)
{
	struct vmfd *vm = irq_data_get_irq_chip_data(d);

	mutex_lock(&vm->irq_lock);
}

/* ... and after: now the mask can be written over the slow bus. */
static void vmfd_irq_bus_sync_unlock(struct irq_data *d)
{
	struct vmfd *vm = irq_data_get_irq_chip_data(d);

	regmap_write(vm->regmap, VMFD_IRQ_MASK, vm->irq_mask);
	mutex_unlock(&vm->irq_lock);
}

static const struct irq_chip vmfd_irq_chip = {
	.name			= "vmfd",
	.irq_mask		= vmfd_irq_mask,
	.irq_unmask		= vmfd_irq_unmask,
	.irq_bus_lock		= vmfd_irq_bus_lock,
	.irq_bus_sync_unlock	= vmfd_irq_bus_sync_unlock,
	.flags			= IRQCHIP_SKIP_SET_WAKE,
};

static int vmfd_irq_map(struct irq_domain *d, unsigned int virq,
			irq_hw_number_t hwirq)
{
	irq_set_chip_data(virq, d->host_data);
	irq_set_chip_and_handler(virq, &vmfd_irq_chip, handle_simple_irq);
	irq_set_nested_thread(virq, true);	/* run in the core's thread */
	irq_set_noprobe(virq);
	return 0;
}

static void vmfd_irq_unmap(struct irq_domain *d, unsigned int virq)
{
	irq_set_nested_thread(virq, false);
	irq_set_chip_and_handler(virq, NULL, NULL);
	irq_set_chip_data(virq, NULL);
}

static const struct irq_domain_ops vmfd_irq_domain_ops = {
	.map	= vmfd_irq_map,
	.unmap	= vmfd_irq_unmap,
	.xlate	= irq_domain_xlate_onecell,
};

/*
 * The chip's threaded interrupt handler. With real hardware it is
 * registered by devm_request_threaded_irq(dev, client->irq, NULL,
 * vmfd_irq_thread, IRQF_ONESHOT, ...); here the debugfs "hardware"
 * calls it. Reads the status, dispatches each pending, unmasked source
 * to the cell's handler, then acknowledges.
 */
static irqreturn_t vmfd_irq_thread(int irq, void *data)
{
	struct vmfd *vm = data;
	unsigned int status, mask;
	unsigned long pending;
	int bit;

	if (regmap_read(vm->regmap, VMFD_IRQ_STATUS, &status) ||
	    regmap_read(vm->regmap, VMFD_IRQ_MASK, &mask))
		return IRQ_NONE;
	pending = status & ~mask;
	if (!pending)
		return IRQ_NONE;

	for_each_set_bit(bit, &pending, VMFD_NR_IRQS) {
		unsigned int virq = irq_find_mapping(vm->domain, bit);

		if (virq)	/* 0: no cell ever mapped this source */
			handle_nested_irq(virq);
	}

	regmap_write(vm->regmap, VMFD_IRQ_STATUS, pending);
	return IRQ_HANDLED;
}

static void vmfd_irq_domain_remove(void *data)
{
	struct vmfd *vm = data;
	int i;

	for (i = 0; i < VMFD_NR_IRQS; i++)
		irq_dispose_mapping(irq_find_mapping(vm->domain, i));
	irq_domain_remove(vm->domain);
}

/* ------------------------------------------------------------------ */
/* Cells                                                               */
/* ------------------------------------------------------------------ */

/* IRQ resources are hwirq numbers, translated through the domain. */
static const struct resource vmfd_hwmon_res[] = {
	DEFINE_RES_IRQ_NAMED(VMFD_IRQ_TEMP, "temp-alert"),
};

static const struct resource vmfd_extcon_res[] = {
	DEFINE_RES_IRQ_NAMED(VMFD_IRQ_VBUS, "vbus"),
};

static const struct mfd_cell vmfd_cells[] = {
	MFD_CELL_NAME("vmfd-gpio"),
	MFD_CELL_NAME("vmfd-led"),
	MFD_CELL_RES("vmfd-hwmon", vmfd_hwmon_res),
	MFD_CELL_RES("vmfd-extcon", vmfd_extcon_res),
};

/* ------------------------------------------------------------------ */
/* debugfs: the outside world                                          */
/* ------------------------------------------------------------------ */

/* Latch an interrupt source in the chip and run the handler. */
static void vmfd_raise(struct vmfd *vm, int hwirq)
{
	spin_lock(&vm->hw_lock);
	vm->hw[VMFD_IRQ_STATUS] |= BIT(hwirq);
	spin_unlock(&vm->hw_lock);
	mutex_lock(&vm->sim_lock);
	vmfd_irq_thread(0, vm);
	mutex_unlock(&vm->sim_lock);
}

static int vmfd_temp_set(void *data, u64 val)
{
	struct vmfd *vm = data;
	bool alert;

	if (val > 255)
		return -EINVAL;
	spin_lock(&vm->hw_lock);
	vm->hw[VMFD_TEMP] = val;
	alert = val >= vm->hw[VMFD_TEMP_HIGH];
	spin_unlock(&vm->hw_lock);
	if (alert)
		vmfd_raise(vm, VMFD_IRQ_TEMP);
	return 0;
}
DEFINE_DEBUGFS_ATTRIBUTE(vmfd_temp_fops, NULL, vmfd_temp_set, "%llu\n");

static int vmfd_vbus_set(void *data, u64 val)
{
	struct vmfd *vm = data;

	spin_lock(&vm->hw_lock);
	if (val)
		vm->hw[VMFD_STATUS] |= VMFD_STATUS_VBUS;
	else
		vm->hw[VMFD_STATUS] &= ~VMFD_STATUS_VBUS;
	spin_unlock(&vm->hw_lock);
	vmfd_raise(vm, VMFD_IRQ_VBUS);
	return 0;
}
DEFINE_DEBUGFS_ATTRIBUTE(vmfd_vbus_fops, NULL, vmfd_vbus_set, "%llu\n");

static int vmfd_gpio_in_set(void *data, u64 val)
{
	struct vmfd *vm = data;

	spin_lock(&vm->hw_lock);
	vm->gpio_ext = val & GENMASK(VMFD_NGPIO - 1, 0);
	spin_unlock(&vm->hw_lock);
	return 0;
}
DEFINE_DEBUGFS_ATTRIBUTE(vmfd_gpio_in_fops, NULL, vmfd_gpio_in_set, "%llu\n");

static void vmfd_debugfs_remove(void *data)
{
	debugfs_remove_recursive(data);
}

/* ------------------------------------------------------------------ */
/* probe and PM                                                        */
/* ------------------------------------------------------------------ */

static int vmfd_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	unsigned int id;
	struct vmfd *vm;
	int ret;

	vm = devm_kzalloc(dev, sizeof(*vm), GFP_KERNEL);
	if (!vm)
		return -ENOMEM;
	vm->dev = dev;
	spin_lock_init(&vm->hw_lock);
	ret = devm_mutex_init(dev, &vm->irq_lock);
	if (!ret)
		ret = devm_mutex_init(dev, &vm->sim_lock);
	if (ret)
		return ret;
	/* power-on reset values of the chip */
	vm->hw[VMFD_CHIP_ID] = VMFD_ID;
	vm->hw[VMFD_TEMP] = 30;
	vm->hw[VMFD_TEMP_HIGH] = 70;
	vm->hw[VMFD_IRQ_MASK] = 0xff;
	vm->irq_mask = 0xff;
	vm->gpio_ext = 0x5;
	platform_set_drvdata(pdev, vm);

	/* 1. bus access: children find this regmap through dev_get_regmap() */
	vm->regmap = devm_regmap_init(dev, NULL, vm, &vmfd_regmap_config);
	if (IS_ERR(vm->regmap))
		return dev_err_probe(dev, PTR_ERR(vm->regmap), "regmap\n");

	/* 2. is it really our chip? */
	ret = regmap_read(vm->regmap, VMFD_CHIP_ID, &id);
	if (ret)
		return dev_err_probe(dev, ret, "cannot read chip ID\n");
	if (id != VMFD_ID)
		return dev_err_probe(dev, -ENODEV, "unknown chip %#x\n", id);

	/* 3. interrupt demultiplexer for the cells */
	vm->domain = irq_domain_create_linear(dev_fwnode(dev), VMFD_NR_IRQS,
					      &vmfd_irq_domain_ops, vm);
	if (!vm->domain)
		return -ENOMEM;
	ret = devm_add_action_or_reset(dev, vmfd_irq_domain_remove, vm);
	if (ret)
		return ret;

	vm->dbg = debugfs_create_dir("vmfd", NULL);
	debugfs_create_file_unsafe("temp", 0200, vm->dbg, vm, &vmfd_temp_fops);
	debugfs_create_file_unsafe("vbus", 0200, vm->dbg, vm, &vmfd_vbus_fops);
	debugfs_create_file_unsafe("gpio_in", 0200, vm->dbg, vm,
				   &vmfd_gpio_in_fops);
	ret = devm_add_action_or_reset(dev, vmfd_debugfs_remove, vm->dbg);
	if (ret)
		return ret;

	/*
	 * 4. the cells. devm: they are removed before the domain and the
	 * regmap they use. PLATFORM_DEVID_AUTO avoids name clashes when the
	 * board has two such chips.
	 */
	ret = devm_mfd_add_devices(dev, PLATFORM_DEVID_AUTO, vmfd_cells,
				   ARRAY_SIZE(vmfd_cells), NULL, 0, vm->domain);
	if (ret)
		return dev_err_probe(dev, ret, "cannot add cells\n");

	dev_info(dev, "chip %#x, %zu cells\n", id, ARRAY_SIZE(vmfd_cells));
	return 0;
}

/*
 * System sleep: the chip loses power. Stop bus traffic (cache-only),
 * mark the cache dirty; on resume write the cached registers back. The
 * cells' own callbacks run before (suspend) and after (resume) these,
 * because children suspend first.
 */
static int vmfd_suspend(struct device *dev)
{
	struct vmfd *vm = dev_get_drvdata(dev);

	regcache_cache_only(vm->regmap, true);
	regcache_mark_dirty(vm->regmap);
	return 0;
}

static int vmfd_resume(struct device *dev)
{
	struct vmfd *vm = dev_get_drvdata(dev);

	regcache_cache_only(vm->regmap, false);
	return regcache_sync(vm->regmap);
}

static DEFINE_SIMPLE_DEV_PM_OPS(vmfd_pm_ops, vmfd_suspend, vmfd_resume);

static const struct of_device_id vmfd_of_match[] = {
	{ .compatible = "example,vmfd" },
	{ }
};
MODULE_DEVICE_TABLE(of, vmfd_of_match);

static const struct platform_device_id vmfd_ids[] = {
	{ .name = "vmfd" },
	{ }
};
MODULE_DEVICE_TABLE(platform, vmfd_ids);

static struct platform_driver vmfd_driver = {
	.probe		= vmfd_probe,
	.id_table	= vmfd_ids,
	.driver		= {
		.name		= "vmfd",
		.of_match_table	= vmfd_of_match,
		.pm		= pm_sleep_ptr(&vmfd_pm_ops),
	},
};
module_platform_driver(vmfd_driver);

MODULE_DESCRIPTION("SDK template: MFD core with shared regmap and IRQ domain");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
