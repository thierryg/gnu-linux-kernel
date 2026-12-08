// SPDX-License-Identifier: GPL-2.0
/*
 * vmfd_led.c - LED cell of the vmfd chip: one LED with 256 brightness
 * levels in register VMFD_LED. Register access may sleep, so the driver
 * implements brightness_set_blocking (the LED core then calls it from a
 * workqueue when a trigger changes the brightness in atomic context).
 *
 * sysfs: /sys/class/leds/vmfd:green:status/{brightness,max_brightness,
 *        trigger}
 */
#include <linux/leds.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>

#include "vmfd.h"

struct vmfd_led {
	struct led_classdev cdev;
	struct regmap *regmap;
};

static int vmfd_led_set(struct led_classdev *cdev, enum led_brightness b)
{
	struct vmfd_led *vl = container_of(cdev, struct vmfd_led, cdev);

	return regmap_write(vl->regmap, VMFD_LED, b);
}

static enum led_brightness vmfd_led_get(struct led_classdev *cdev)
{
	struct vmfd_led *vl = container_of(cdev, struct vmfd_led, cdev);
	unsigned int val;

	return regmap_read(vl->regmap, VMFD_LED, &val) ? LED_OFF : val;
}

static int vmfd_led_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct vmfd_led *vl;

	vl = devm_kzalloc(dev, sizeof(*vl), GFP_KERNEL);
	if (!vl)
		return -ENOMEM;
	vl->regmap = dev_get_regmap(dev->parent, NULL);
	if (!vl->regmap)
		return dev_err_probe(dev, -ENODEV, "no parent regmap\n");

	/* name: "devicename:color:function", see Documentation/leds */
	vl->cdev.name = "vmfd:green:status";
	vl->cdev.max_brightness = 255;
	vl->cdev.brightness_set_blocking = vmfd_led_set;
	vl->cdev.brightness_get = vmfd_led_get;
	/* the LED is turned off by the core on system suspend */
	vl->cdev.flags = LED_CORE_SUSPENDRESUME;
	return devm_led_classdev_register(dev, &vl->cdev);
}

static const struct platform_device_id vmfd_led_ids[] = {
	{ .name = "vmfd-led" },
	{ }
};
MODULE_DEVICE_TABLE(platform, vmfd_led_ids);

static struct platform_driver vmfd_led_driver = {
	.probe		= vmfd_led_probe,
	.id_table	= vmfd_led_ids,
	.driver		= { .name = "vmfd-led" },
};
module_platform_driver(vmfd_led_driver);

MODULE_DESCRIPTION("SDK template: LED cell of an MFD");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
