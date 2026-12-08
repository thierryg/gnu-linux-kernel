// SPDX-License-Identifier: GPL-2.0
/*
 * kdt_sensor_drv.c - a platform driver written the 7.3 way.
 *
 *  - matches by name (id_table), by Device Tree compatible and by ACPI ID;
 *  - reads its configuration through the firmware-agnostic device property
 *    API (DT, ACPI _DSD or software nodes all work);
 *  - allocates everything with devm_*: no error unwinding, nothing to free
 *    in remove(), which returns void since 6.11;
 *  - exposes sysfs attributes through driver.dev_groups, so the driver core
 *    creates them before the KOBJ_BIND uevent and removes them at unbind.
 */
#include <linux/cleanup.h>
#include <linux/device.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/property.h>
#include <linux/sysfs.h>

struct kdt_sensor {
	struct device *dev;
	struct mutex lock;	/* protects the fields below */
	const char *label;
	u32 period_ms;
	unsigned int threshold;
	unsigned int samples;
};

/* Simulated reading: a saw-tooth that depends on the sample count. */
static ssize_t value_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct kdt_sensor *s = dev_get_drvdata(dev);
	unsigned int v;

	guard(mutex)(&s->lock);
	v = (s->samples++ * 7) % 100;
	return sysfs_emit(buf, "%u%s\n", v, v > s->threshold ? " ALARM" : "");
}
static DEVICE_ATTR_RO(value);

static ssize_t threshold_show(struct device *dev,
			      struct device_attribute *attr, char *buf)
{
	struct kdt_sensor *s = dev_get_drvdata(dev);

	guard(mutex)(&s->lock);
	return sysfs_emit(buf, "%u\n", s->threshold);
}

static ssize_t threshold_store(struct device *dev,
			       struct device_attribute *attr,
			       const char *buf, size_t count)
{
	struct kdt_sensor *s = dev_get_drvdata(dev);
	unsigned int v;
	int ret;

	ret = kstrtouint(buf, 0, &v);
	if (ret)
		return ret;
	if (v > 99)
		return -ERANGE;
	scoped_guard(mutex, &s->lock)
		s->threshold = v;
	return count;
}
static DEVICE_ATTR_RW(threshold);

static ssize_t label_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct kdt_sensor *s = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%s\n", s->label);
}
static DEVICE_ATTR_RO(label);

static ssize_t period_ms_show(struct device *dev,
			      struct device_attribute *attr, char *buf)
{
	struct kdt_sensor *s = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%u\n", s->period_ms);
}
static DEVICE_ATTR_RO(period_ms);

static struct attribute *kdt_sensor_attrs[] = {
	&dev_attr_value.attr,
	&dev_attr_threshold.attr,
	&dev_attr_label.attr,
	&dev_attr_period_ms.attr,
	NULL
};
ATTRIBUTE_GROUPS(kdt_sensor);	/* defines kdt_sensor_groups[] */

static void kdt_sensor_release_action(void *data)
{
	struct kdt_sensor *s = data;

	/* devres actions run in reverse order, after remove() */
	dev_info(s->dev, "devres: powering sensor down\n");
}

static int kdt_sensor_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct resource *res;
	struct kdt_sensor *s;
	int ret;

	s = devm_kzalloc(dev, sizeof(*s), GFP_KERNEL);
	if (!s)
		return -ENOMEM;
	s->dev = dev;

	ret = devm_mutex_init(dev, &s->lock);
	if (ret)
		return ret;

	/* Firmware-agnostic properties, with defaults when absent */
	if (device_property_read_string(dev, "label", &s->label))
		s->label = dev_name(dev);
	s->period_ms = 1000;
	device_property_read_u32(dev, "kdt,period-ms", &s->period_ms);
	if (s->period_ms < 10)
		return dev_err_probe(dev, -EINVAL, "period %u ms too short\n",
				     s->period_ms);
	s->threshold = 80;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (res)
		dev_info(dev, "register window %pR (not mapped: no hardware)\n",
			 res);

	ret = devm_add_action_or_reset(dev, kdt_sensor_release_action, s);
	if (ret)
		return ret;

	platform_set_drvdata(pdev, s);
	dev_info(dev, "probed: label=%s period=%u ms\n", s->label,
		 s->period_ms);
	return 0;
}

static void kdt_sensor_remove(struct platform_device *pdev)
{
	struct kdt_sensor *s = platform_get_drvdata(pdev);

	dev_info(&pdev->dev, "remove: %u samples read\n", s->samples);
}

static const struct platform_device_id kdt_sensor_ids[] = {
	{ .name = "kdt-sensor" },
	{ }
};
MODULE_DEVICE_TABLE(platform, kdt_sensor_ids);

static const struct of_device_id kdt_sensor_of_match[] = {
	{ .compatible = "kdt,sensor" },
	{ }
};
MODULE_DEVICE_TABLE(of, kdt_sensor_of_match);

static const struct acpi_device_id kdt_sensor_acpi_match[] = {
	{ "KDTS0001" },
	{ }
};
MODULE_DEVICE_TABLE(acpi, kdt_sensor_acpi_match);

static struct platform_driver kdt_sensor_driver = {
	.probe = kdt_sensor_probe,
	.remove = kdt_sensor_remove,
	.id_table = kdt_sensor_ids,
	.driver = {
		.name = "kdt_sensor",
		.of_match_table = kdt_sensor_of_match,
		.acpi_match_table = kdt_sensor_acpi_match,
		.dev_groups = kdt_sensor_groups,
	},
};
module_platform_driver(kdt_sensor_driver);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("Platform driver demo with sysfs attributes and devm");
