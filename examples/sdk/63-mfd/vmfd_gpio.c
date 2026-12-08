// SPDX-License-Identifier: GPL-2.0
/*
 * vmfd_gpio.c - GPIO cell of the vmfd chip: 4 lines behind the parent's
 * regmap (GPIO_DIR, GPIO_OUT, GPIO_IN). The chip is on a slow bus, so
 * can_sleep = true: consumers must use the gpiod_*_cansleep() accessors.
 * (CONFIG_GPIO_REGMAP's gpio_regmap_register() does the same generically.)
 */
#include <linux/gpio/driver.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>

#include "vmfd.h"

struct vmfd_gpio {
	struct gpio_chip gc;
	struct regmap *regmap;
};

static int vmfd_gpio_get_direction(struct gpio_chip *gc, unsigned int off)
{
	struct vmfd_gpio *vg = gpiochip_get_data(gc);
	unsigned int dir;
	int ret;

	ret = regmap_read(vg->regmap, VMFD_GPIO_DIR, &dir);
	if (ret)
		return ret;
	return dir & BIT(off) ? GPIO_LINE_DIRECTION_OUT : GPIO_LINE_DIRECTION_IN;
}

static int vmfd_gpio_direction_input(struct gpio_chip *gc, unsigned int off)
{
	struct vmfd_gpio *vg = gpiochip_get_data(gc);

	/* regmap_update_bits: read-modify-write under the regmap lock */
	return regmap_update_bits(vg->regmap, VMFD_GPIO_DIR, BIT(off), 0);
}

static int vmfd_gpio_direction_output(struct gpio_chip *gc, unsigned int off,
				      int val)
{
	struct vmfd_gpio *vg = gpiochip_get_data(gc);
	int ret;

	/* value first, then direction: no glitch on the pin */
	ret = regmap_update_bits(vg->regmap, VMFD_GPIO_OUT, BIT(off),
				 val ? BIT(off) : 0);
	if (ret)
		return ret;
	return regmap_update_bits(vg->regmap, VMFD_GPIO_DIR, BIT(off), BIT(off));
}

static int vmfd_gpio_get(struct gpio_chip *gc, unsigned int off)
{
	struct vmfd_gpio *vg = gpiochip_get_data(gc);
	unsigned int in;
	int ret;

	ret = regmap_read(vg->regmap, VMFD_GPIO_IN, &in);
	return ret ? ret : !!(in & BIT(off));
}

static int vmfd_gpio_set(struct gpio_chip *gc, unsigned int off, int val)
{
	struct vmfd_gpio *vg = gpiochip_get_data(gc);

	return regmap_update_bits(vg->regmap, VMFD_GPIO_OUT, BIT(off),
				  val ? BIT(off) : 0);
}

static int vmfd_gpio_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct vmfd_gpio *vg;

	vg = devm_kzalloc(dev, sizeof(*vg), GFP_KERNEL);
	if (!vg)
		return -ENOMEM;
	/* The shared regmap of the MFD core (NULL: the unnamed/only one). */
	vg->regmap = dev_get_regmap(dev->parent, NULL);
	if (!vg->regmap)
		return dev_err_probe(dev, -ENODEV, "no parent regmap\n");

	vg->gc.label = "vmfd-gpio";
	vg->gc.parent = dev;
	vg->gc.owner = THIS_MODULE;
	vg->gc.base = -1;
	vg->gc.ngpio = VMFD_NGPIO;
	vg->gc.can_sleep = true;
	vg->gc.get_direction = vmfd_gpio_get_direction;
	vg->gc.direction_input = vmfd_gpio_direction_input;
	vg->gc.direction_output = vmfd_gpio_direction_output;
	vg->gc.get = vmfd_gpio_get;
	vg->gc.set = vmfd_gpio_set;
	return devm_gpiochip_add_data(dev, &vg->gc, vg);
}

/* MFD cells match by platform device name (MODULE_ALIAS platform:...). */
static const struct platform_device_id vmfd_gpio_ids[] = {
	{ .name = "vmfd-gpio" },
	{ }
};
MODULE_DEVICE_TABLE(platform, vmfd_gpio_ids);

static struct platform_driver vmfd_gpio_driver = {
	.probe		= vmfd_gpio_probe,
	.id_table	= vmfd_gpio_ids,
	.driver		= { .name = "vmfd-gpio" },
};
module_platform_driver(vmfd_gpio_driver);

MODULE_DESCRIPTION("SDK template: GPIO cell of an MFD");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
