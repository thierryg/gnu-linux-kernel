// SPDX-License-Identifier: GPL-2.0
/*
 * vmfd_extcon.c - cable-detection cell of the vmfd chip (extcon provider).
 *
 * extcon ("external connector") reports which cables are attached: USB,
 * USB-HOST, charger types, HDMI, jack... A provider declares the cables it
 * can detect and calls extcon_set_state_sync() when one changes; consumers
 * (USB PHY/OTG controller, charger driver) register a notifier with
 * extcon_register_notifier() and user space sees
 *   /sys/class/extcon/extconN/{name,state,cable.M/{name,state}}
 * plus a KOBJ_CHANGE uevent with STATE=USB=1.
 * For USB roles the usb_role_switch class is now preferred,
 * and the typec class for Type-C; extcon remains for simple detectors.
 */
#include <linux/extcon-provider.h>
#include <linux/interrupt.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>

#include "vmfd.h"

static const unsigned int vmfd_cables[] = {
	EXTCON_USB,
	EXTCON_NONE,	/* terminator */
};

struct vmfd_extcon {
	struct regmap *regmap;
	struct extcon_dev *edev;
};

/* Read the VBUS comparator and publish the cable state. */
static int vmfd_extcon_update(struct vmfd_extcon *ve)
{
	unsigned int status;
	int ret;

	ret = regmap_read(ve->regmap, VMFD_STATUS, &status);
	if (ret)
		return ret;
	return extcon_set_state_sync(ve->edev, EXTCON_USB,
				     status & VMFD_STATUS_VBUS);
}

/* Nested threaded handler: may sleep (regmap, extcon notifiers). */
static irqreturn_t vmfd_extcon_irq(int irq, void *data)
{
	vmfd_extcon_update(data);
	return IRQ_HANDLED;
}

static int vmfd_extcon_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct vmfd_extcon *ve;
	int irq, ret;

	ve = devm_kzalloc(dev, sizeof(*ve), GFP_KERNEL);
	if (!ve)
		return -ENOMEM;
	ve->regmap = dev_get_regmap(dev->parent, NULL);
	if (!ve->regmap)
		return dev_err_probe(dev, -ENODEV, "no parent regmap\n");

	ve->edev = devm_extcon_dev_allocate(dev, vmfd_cables);
	if (IS_ERR(ve->edev))
		return PTR_ERR(ve->edev);
	ret = devm_extcon_dev_register(dev, ve->edev);
	if (ret)
		return dev_err_probe(dev, ret, "cannot register extcon\n");

	irq = platform_get_irq_byname(pdev, "vbus");
	if (irq < 0)
		return irq;
	ret = devm_request_threaded_irq(dev, irq, NULL, vmfd_extcon_irq,
					IRQF_ONESHOT, "vmfd-vbus", ve);
	if (ret)
		return dev_err_probe(dev, ret, "cannot request IRQ\n");

	/* initial state: a cable may already be plugged at boot */
	return vmfd_extcon_update(ve);
}

static const struct platform_device_id vmfd_extcon_ids[] = {
	{ .name = "vmfd-extcon" },
	{ }
};
MODULE_DEVICE_TABLE(platform, vmfd_extcon_ids);

static struct platform_driver vmfd_extcon_driver = {
	.probe		= vmfd_extcon_probe,
	.id_table	= vmfd_extcon_ids,
	.driver		= { .name = "vmfd-extcon" },
};
module_platform_driver(vmfd_extcon_driver);

MODULE_DESCRIPTION("SDK template: extcon (cable detection) cell of an MFD");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
