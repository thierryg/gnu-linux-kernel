// SPDX-License-Identifier: GPL-2.0
/*
 * vgpio_consumer.c - SDK template: a GPIO consumer driver.
 *
 * It needs two GPIOs described by firmware (DT, ACPI _DSD or a software
 * node): "button-gpios" (input, interrupt on both edges) and "led-gpios"
 * (output). Every edge on the button copies its level to the LED from a
 * threaded interrupt handler and counts presses.
 *
 * sysfs ABI (device attributes, documented as a driver would do in
 * Documentation/ABI/testing/sysfs-driver-vgpio-consumer):
 *   presses   (RO) number of rising edges seen on the button
 *   led       (RW) current LED state; writing overrides it
 *
 * Shows: devm_gpiod_get() with consumer ids, gpiod_to_irq(),
 * devm_request_threaded_irq() with IRQF_ONESHOT, _cansleep accessors from
 * thread context, dev_groups for race-free sysfs creation, a mutex
 * protecting state shared by the IRQ thread and sysfs.
 */
#include <linux/gpio/consumer.h>
#include <linux/interrupt.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/sysfs.h>

struct vgpio_consumer {
	struct device *dev;
	struct gpio_desc *button;
	struct gpio_desc *led;
	int irq;
	struct mutex lock;	/* serializes LED updates and counters */
	unsigned int presses;
};

/*
 * Threaded handler: runs in a kernel thread, may sleep, so the _cansleep
 * accessors are allowed (needed when the GPIO sits on an I2C expander).
 */
static irqreturn_t vgpio_consumer_irq_thread(int irq, void *data)
{
	struct vgpio_consumer *vc = data;
	int level;

	level = gpiod_get_value_cansleep(vc->button);
	if (level < 0)
		return IRQ_NONE;

	mutex_lock(&vc->lock);
	if (level)
		vc->presses++;
	gpiod_set_value_cansleep(vc->led, level);
	mutex_unlock(&vc->lock);

	dev_dbg(vc->dev, "button %s\n", level ? "pressed" : "released");
	return IRQ_HANDLED;
}

static ssize_t presses_show(struct device *dev, struct device_attribute *attr,
			    char *buf)
{
	struct vgpio_consumer *vc = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%u\n", READ_ONCE(vc->presses));
}
static DEVICE_ATTR_RO(presses);

static ssize_t led_show(struct device *dev, struct device_attribute *attr,
			char *buf)
{
	struct vgpio_consumer *vc = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", gpiod_get_value_cansleep(vc->led));
}

static ssize_t led_store(struct device *dev, struct device_attribute *attr,
			 const char *buf, size_t count)
{
	struct vgpio_consumer *vc = dev_get_drvdata(dev);
	bool on;
	int ret;

	ret = kstrtobool(buf, &on);
	if (ret)
		return ret;
	mutex_lock(&vc->lock);
	ret = gpiod_set_value_cansleep(vc->led, on);
	mutex_unlock(&vc->lock);
	return ret ?: count;
}
static DEVICE_ATTR_RW(led);

static struct attribute *vgpio_consumer_attrs[] = {
	&dev_attr_presses.attr,
	&dev_attr_led.attr,
	NULL
};
ATTRIBUTE_GROUPS(vgpio_consumer);

static int vgpio_consumer_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct vgpio_consumer *vc;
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
	 * "button" looks up the property "button-gpios" (or "button-gpio").
	 * -EPROBE_DEFER is returned while the provider is not there yet:
	 * dev_err_probe() records the reason silently in that case
	 * (see /sys/kernel/debug/devices_deferred).
	 */
	vc->button = devm_gpiod_get(dev, "button", GPIOD_IN);
	if (IS_ERR(vc->button))
		return dev_err_probe(dev, PTR_ERR(vc->button), "no button GPIO\n");

	/* GPIOD_OUT_LOW: requested as output, logically off (polarity aware). */
	vc->led = devm_gpiod_get(dev, "led", GPIOD_OUT_LOW);
	if (IS_ERR(vc->led))
		return dev_err_probe(dev, PTR_ERR(vc->led), "no LED GPIO\n");
	gpiod_set_consumer_name(vc->led, "vgpio-consumer-led");

	vc->irq = gpiod_to_irq(vc->button);
	if (vc->irq < 0)
		return dev_err_probe(dev, vc->irq, "button has no IRQ\n");

	/*
	 * No hard handler (NULL): IRQF_ONESHOT is then mandatory so the line
	 * stays masked until the thread has run.
	 */
	ret = devm_request_threaded_irq(dev, vc->irq, NULL,
					vgpio_consumer_irq_thread,
					IRQF_TRIGGER_RISING |
					IRQF_TRIGGER_FALLING | IRQF_ONESHOT,
					dev_name(dev), vc);
	if (ret)
		return dev_err_probe(dev, ret, "cannot request IRQ %d\n",
				     vc->irq);

	dev_info(dev, "button on IRQ %d, LED ready\n", vc->irq);
	return 0;
}

static const struct of_device_id vgpio_consumer_of_match[] = {
	{ .compatible = "example,vgpio-consumer" },
	{ }
};
MODULE_DEVICE_TABLE(of, vgpio_consumer_of_match);

static const struct platform_device_id vgpio_consumer_ids[] = {
	{ .name = "vgpio-consumer" },
	{ }
};
MODULE_DEVICE_TABLE(platform, vgpio_consumer_ids);

static struct platform_driver vgpio_consumer_driver = {
	.probe		= vgpio_consumer_probe,
	.id_table	= vgpio_consumer_ids,
	.driver		= {
		.name		= "vgpio-consumer",
		.of_match_table	= vgpio_consumer_of_match,
		.dev_groups	= vgpio_consumer_groups,
	},
};
module_platform_driver(vgpio_consumer_driver);

MODULE_DESCRIPTION("SDK template: GPIO consumer (button IRQ + LED)");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
