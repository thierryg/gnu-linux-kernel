// SPDX-License-Identifier: GPL-2.0
/*
 * vreg_consumer.c - SDK template: a device powered by a regulator.
 *
 * The supply is named "vdd" (DT: vdd-supply = <&ldo1>; board code:
 * REGULATOR_SUPPLY("vdd", "vreg-consumer")). The driver follows the
 * standard pattern: the supply is switched on in runtime_resume and off
 * in runtime_suspend, so it is powered only while the device is in use.
 *
 * sysfs ABI of the consumer device:
 *   busy       (RW) 1: take a runtime PM reference (device in use), 0: drop it
 *   microvolts (RW) requested supply voltage (regulator_set_voltage)
 *   events     (RO) number of regulator notifications received
 */
#include <linux/err.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/notifier.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/regulator/consumer.h>
#include <linux/sysfs.h>

struct vreg_consumer {
	struct device *dev;
	struct regulator *vdd;
	struct notifier_block nb;
	struct mutex lock;	/* protects busy */
	bool busy;
	atomic_t events;
};

/*
 * Regulator notifier: called by the regulator core (process context) on
 * enable/disable/voltage changes and on faults reported by the provider.
 */
static int vreg_consumer_notify(struct notifier_block *nb,
				unsigned long event, void *data)
{
	struct vreg_consumer *vc = container_of(nb, struct vreg_consumer, nb);

	atomic_inc(&vc->events);
	if (event & REGULATOR_EVENT_OVER_CURRENT)
		dev_warn(vc->dev, "supply over-current: stopping I/O\n");
	if (event & REGULATOR_EVENT_VOLTAGE_CHANGE)
		dev_info(vc->dev, "supply now %lu uV\n", (unsigned long)data);
	if (event & REGULATOR_EVENT_ENABLE)
		dev_info(vc->dev, "supply enabled\n");
	if (event & REGULATOR_EVENT_DISABLE)
		dev_info(vc->dev, "supply disabled\n");
	return NOTIFY_OK;
}

/* Runtime PM: power the device down -> its supply can be cut. */
static int vreg_consumer_runtime_suspend(struct device *dev)
{
	struct vreg_consumer *vc = dev_get_drvdata(dev);

	return regulator_disable(vc->vdd);
}

/* Power it up again: enable the supply (waits for enable_time/ramp). */
static int vreg_consumer_runtime_resume(struct device *dev)
{
	struct vreg_consumer *vc = dev_get_drvdata(dev);

	return regulator_enable(vc->vdd);
}

static DEFINE_RUNTIME_DEV_PM_OPS(vreg_consumer_pm, vreg_consumer_runtime_suspend,
				 vreg_consumer_runtime_resume, NULL);

static ssize_t busy_show(struct device *dev, struct device_attribute *attr,
			 char *buf)
{
	struct vreg_consumer *vc = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", vc->busy);
}

static ssize_t busy_store(struct device *dev, struct device_attribute *attr,
			  const char *buf, size_t count)
{
	struct vreg_consumer *vc = dev_get_drvdata(dev);
	bool busy;
	int ret = 0;

	ret = kstrtobool(buf, &busy);
	if (ret)
		return ret;

	mutex_lock(&vc->lock);
	if (busy && !vc->busy)
		ret = pm_runtime_resume_and_get(dev);
	else if (!busy && vc->busy)
		pm_runtime_put(dev);
	if (!ret)
		vc->busy = busy;
	mutex_unlock(&vc->lock);
	return ret ?: count;
}
static DEVICE_ATTR_RW(busy);

static ssize_t microvolts_show(struct device *dev,
			       struct device_attribute *attr, char *buf)
{
	struct vreg_consumer *vc = dev_get_drvdata(dev);
	int uv = regulator_get_voltage(vc->vdd);

	return uv < 0 ? uv : sysfs_emit(buf, "%d\n", uv);
}

static ssize_t microvolts_store(struct device *dev,
				struct device_attribute *attr,
				const char *buf, size_t count)
{
	struct vreg_consumer *vc = dev_get_drvdata(dev);
	int uv, ret;

	ret = kstrtoint(buf, 0, &uv);
	if (ret)
		return ret;
	/* Ask for a window: the core picks the lowest selector inside it. */
	ret = regulator_set_voltage(vc->vdd, uv, uv + 49999);
	return ret ?: count;
}
static DEVICE_ATTR_RW(microvolts);

static ssize_t events_show(struct device *dev, struct device_attribute *attr,
			   char *buf)
{
	struct vreg_consumer *vc = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", atomic_read(&vc->events));
}
static DEVICE_ATTR_RO(events);

static struct attribute *vreg_consumer_attrs[] = {
	&dev_attr_busy.attr,
	&dev_attr_microvolts.attr,
	&dev_attr_events.attr,
	NULL
};
ATTRIBUTE_GROUPS(vreg_consumer);

/* Drop a "busy" reference still held when the device goes away. */
static void vreg_consumer_release_busy(void *data)
{
	struct vreg_consumer *vc = data;

	if (vc->busy)
		pm_runtime_put_sync(vc->dev);
}

static int vreg_consumer_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct vreg_consumer *vc;
	int ret;

	vc = devm_kzalloc(dev, sizeof(*vc), GFP_KERNEL);
	if (!vc)
		return -ENOMEM;
	vc->dev = dev;
	ret = devm_mutex_init(dev, &vc->lock);
	if (ret)
		return ret;
	platform_set_drvdata(pdev, vc);

	/*
	 * devm_regulator_get(): -EPROBE_DEFER until the provider is there. If
	 * no supply is described at all, the core returns a dummy regulator
	 * (with a warning); use devm_regulator_get_optional() when the supply
	 * may legitimately be absent.
	 */
	vc->vdd = devm_regulator_get(dev, "vdd");
	if (IS_ERR(vc->vdd))
		return dev_err_probe(dev, PTR_ERR(vc->vdd), "no vdd supply\n");

	vc->nb.notifier_call = vreg_consumer_notify;
	ret = devm_regulator_register_notifier(vc->vdd, &vc->nb);
	if (ret)
		return dev_err_probe(dev, ret, "cannot register notifier\n");

	/*
	 * The device starts suspended (supply off); devm_pm_runtime_enable()
	 * disables runtime PM again on unbind. The busy action is registered
	 * after it, so it runs first on unbind.
	 */
	pm_runtime_set_suspended(dev);
	ret = devm_pm_runtime_enable(dev);
	if (ret)
		return ret;
	ret = devm_add_action_or_reset(dev, vreg_consumer_release_busy, vc);
	if (ret)
		return ret;

	dev_info(dev, "vdd supply acquired (%d uV)\n",
		 regulator_get_voltage(vc->vdd));
	return 0;
}

static const struct of_device_id vreg_consumer_of_match[] = {
	{ .compatible = "example,vreg-consumer" },
	{ }
};
MODULE_DEVICE_TABLE(of, vreg_consumer_of_match);

static const struct platform_device_id vreg_consumer_ids[] = {
	{ .name = "vreg-consumer" },
	{ }
};
MODULE_DEVICE_TABLE(platform, vreg_consumer_ids);

static struct platform_driver vreg_consumer_driver = {
	.probe		= vreg_consumer_probe,
	.id_table	= vreg_consumer_ids,
	.driver		= {
		.name		= "vreg-consumer",
		.of_match_table	= vreg_consumer_of_match,
		.dev_groups	= vreg_consumer_groups,
		.pm		= pm_ptr(&vreg_consumer_pm),
	},
};
module_platform_driver(vreg_consumer_driver);

MODULE_DESCRIPTION("SDK template: regulator consumer with runtime PM");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
