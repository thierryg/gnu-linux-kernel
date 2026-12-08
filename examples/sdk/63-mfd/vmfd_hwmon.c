// SPDX-License-Identifier: GPL-2.0
/*
 * vmfd_hwmon.c - temperature-sensor cell of the vmfd chip.
 *
 * hwmon ABI (Documentation/hwmon/sysfs-interface.rst), millidegrees C:
 *   temp1_input      (RO) current temperature
 *   temp1_max        (RW) alert threshold (register VMFD_TEMP_HIGH)
 *   temp1_max_alarm  (RO) 1 once the threshold has been reached
 * The alarm comes from the chip interrupt "temp-alert", delivered by the
 * MFD core as a nested threaded IRQ; hwmon_notify_event() then wakes up
 * poll()ers of temp1_max_alarm and sends a uevent.
 */
#include <linux/hwmon.h>
#include <linux/interrupt.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>

#include "vmfd.h"

struct vmfd_hwmon {
	struct regmap *regmap;
	struct device *hwmon;
	bool alarm;
};

static umode_t vmfd_hwmon_is_visible(const void *data,
				     enum hwmon_sensor_types type,
				     u32 attr, int channel)
{
	switch (attr) {
	case hwmon_temp_input:
	case hwmon_temp_max_alarm:
		return 0444;
	case hwmon_temp_max:
		return 0644;
	default:
		return 0;
	}
}

static int vmfd_hwmon_read(struct device *dev, enum hwmon_sensor_types type,
			   u32 attr, int channel, long *val)
{
	struct vmfd_hwmon *vh = dev_get_drvdata(dev);
	unsigned int reg;
	int ret;

	switch (attr) {
	case hwmon_temp_input:
		ret = regmap_read(vh->regmap, VMFD_TEMP, &reg);
		break;
	case hwmon_temp_max:
		ret = regmap_read(vh->regmap, VMFD_TEMP_HIGH, &reg);
		break;
	case hwmon_temp_max_alarm:
		*val = READ_ONCE(vh->alarm);
		WRITE_ONCE(vh->alarm, false);	/* cleared on read */
		return 0;
	default:
		return -EOPNOTSUPP;
	}
	if (ret)
		return ret;
	*val = reg * 1000;
	return 0;
}

static int vmfd_hwmon_write(struct device *dev, enum hwmon_sensor_types type,
			    u32 attr, int channel, long val)
{
	struct vmfd_hwmon *vh = dev_get_drvdata(dev);

	if (attr != hwmon_temp_max)
		return -EOPNOTSUPP;
	val = clamp_val(DIV_ROUND_CLOSEST(val, 1000), 0, 255);
	return regmap_write(vh->regmap, VMFD_TEMP_HIGH, val);
}

static const struct hwmon_channel_info *const vmfd_hwmon_info[] = {
	HWMON_CHANNEL_INFO(temp, HWMON_T_INPUT | HWMON_T_MAX |
				 HWMON_T_MAX_ALARM),
	NULL
};

static const struct hwmon_ops vmfd_hwmon_ops = {
	.is_visible	= vmfd_hwmon_is_visible,
	.read		= vmfd_hwmon_read,
	.write		= vmfd_hwmon_write,
};

static const struct hwmon_chip_info vmfd_hwmon_chip = {
	.ops	= &vmfd_hwmon_ops,
	.info	= vmfd_hwmon_info,
};

/* Nested threaded handler: runs in the MFD core's handler thread. */
static irqreturn_t vmfd_hwmon_alert(int irq, void *data)
{
	struct vmfd_hwmon *vh = data;

	WRITE_ONCE(vh->alarm, true);
	hwmon_notify_event(vh->hwmon, hwmon_temp, hwmon_temp_max_alarm, 0);
	return IRQ_HANDLED;
}

static int vmfd_hwmon_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct vmfd_hwmon *vh;
	int irq, ret;

	vh = devm_kzalloc(dev, sizeof(*vh), GFP_KERNEL);
	if (!vh)
		return -ENOMEM;
	vh->regmap = dev_get_regmap(dev->parent, NULL);
	if (!vh->regmap)
		return dev_err_probe(dev, -ENODEV, "no parent regmap\n");

	vh->hwmon = devm_hwmon_device_register_with_info(dev, "vmfd", vh,
							 &vmfd_hwmon_chip,
							 NULL);
	if (IS_ERR(vh->hwmon))
		return PTR_ERR(vh->hwmon);

	/* the IRQ resource of the cell, already mapped by the MFD core */
	irq = platform_get_irq_byname(pdev, "temp-alert");
	if (irq < 0)
		return irq;
	/* nested IRQ: thread function only; ONESHOT is required */
	ret = devm_request_threaded_irq(dev, irq, NULL, vmfd_hwmon_alert,
					IRQF_ONESHOT, "vmfd-temp-alert", vh);
	if (ret)
		return dev_err_probe(dev, ret, "cannot request IRQ\n");
	return 0;
}

static const struct platform_device_id vmfd_hwmon_ids[] = {
	{ .name = "vmfd-hwmon" },
	{ }
};
MODULE_DEVICE_TABLE(platform, vmfd_hwmon_ids);

static struct platform_driver vmfd_hwmon_driver = {
	.probe		= vmfd_hwmon_probe,
	.id_table	= vmfd_hwmon_ids,
	.driver		= { .name = "vmfd-hwmon" },
};
module_platform_driver(vmfd_hwmon_driver);

MODULE_DESCRIPTION("SDK template: hwmon cell of an MFD with alarm IRQ");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
