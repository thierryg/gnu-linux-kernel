// SPDX-License-Identifier: GPL-2.0
/*
 * vled.c - SDK template: an LED controller driver on the LED class.
 *
 * The "hardware" is a 4-channel LED controller behind a slow bus (think of
 * an I2C LED driver chip such as the PCA963x): each channel has an 8-bit
 * brightness register and a hardware blink engine with 50 ms granularity.
 * Register writes sleep (usleep_range), so the driver implements
 * brightness_set_blocking; the LED core then calls it from a workqueue when
 * the caller is atomic (timer trigger, oneshot blink...).
 *
 * One led_classdev is registered per firmware child node:
 *	led-controller {
 *		compatible = "example,vled";
 *		#address-cells = <1>; #size-cells = <0>;
 *		led@0 {
 *			reg = <0>;
 *			color = <LED_COLOR_ID_RED>;
 *			function = LED_FUNCTION_STATUS;
 *			linux,default-trigger = "heartbeat";
 *		};
 *	};
 * The LED core composes the name "color:function" from these properties
 * and reads linux,default-trigger and max-brightness itself.
 *
 * sysfs ABI provided by the class: /sys/class/leds/<name>/{brightness,
 * max_brightness, trigger, ...} plus the attributes of the active trigger
 * (delay_on/delay_off for "timer", pattern for "pattern"...).
 */
#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/leds.h>
#include <linux/minmax.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/property.h>
#include <linux/seq_file.h>

#define VLED_CHANNELS		4
#define VLED_BLINK_STEP_MS	50	/* blink engine granularity */
#define VLED_BLINK_MAX_MS	2000

struct vled_chip;

struct vled_channel {
	struct led_classdev cdev;
	struct vled_chip *chip;
	unsigned int reg;		/* channel number from "reg" */
};

struct vled_chip {
	struct device *dev;
	struct mutex lock;		/* the bus: one transfer at a time */
	/* "registers" */
	u8 pwm[VLED_CHANNELS];
	u16 blink_on_ms[VLED_CHANNELS];
	u16 blink_off_ms[VLED_CHANNELS];
	unsigned int writes;		/* bus transfers, for debugfs */
	struct vled_channel ch[VLED_CHANNELS];
	struct dentry *dbg;
};

/* One register write over the "slow bus". Caller holds chip->lock. */
static void vled_write(struct vled_chip *chip)
{
	lockdep_assert_held(&chip->lock);
	usleep_range(100, 200);
	chip->writes++;
}

static struct vled_channel *to_vled(struct led_classdev *cdev)
{
	return container_of(cdev, struct vled_channel, cdev);
}

/*
 * Set the brightness. May sleep. Brightness 0 also stops the hardware
 * blink engine, as the LED API requires.
 */
static int vled_brightness_set(struct led_classdev *cdev,
			       enum led_brightness value)
{
	struct vled_channel *ch = to_vled(cdev);
	struct vled_chip *chip = ch->chip;

	/*
	 * Clamp here too: when a write arrives while the core's deferred
	 * brightness work is still pending, the core passes the raw sysfs
	 * value (delayed_set_value) without clamping it to max_brightness.
	 */
	value = min_t(unsigned int, value, cdev->max_brightness);
	mutex_lock(&chip->lock);
	chip->pwm[ch->reg] = value;
	if (value == LED_OFF)
		chip->blink_on_ms[ch->reg] = chip->blink_off_ms[ch->reg] = 0;
	vled_write(chip);
	mutex_unlock(&chip->lock);
	return 0;
}

/* Read back the brightness register (used by the core at registration). */
static enum led_brightness vled_brightness_get(struct led_classdev *cdev)
{
	struct vled_channel *ch = to_vled(cdev);
	enum led_brightness b;

	mutex_lock(&ch->chip->lock);
	b = ch->chip->pwm[ch->reg];
	mutex_unlock(&ch->chip->lock);
	return b;
}

/*
 * Hardware blink. Both delays 0: choose a default (500/500 ms). The
 * engine supports 50..2000 ms in 50 ms steps: round, report the values
 * actually used, or return -EINVAL so the core falls back to a software
 * timer (it does so for the "timer" trigger).
 */
static int vled_blink_set(struct led_classdev *cdev, unsigned long *delay_on,
			  unsigned long *delay_off)
{
	struct vled_channel *ch = to_vled(cdev);
	struct vled_chip *chip = ch->chip;

	if (!*delay_on && !*delay_off)
		*delay_on = *delay_off = 500;
	if (*delay_on > VLED_BLINK_MAX_MS || *delay_off > VLED_BLINK_MAX_MS ||
	    *delay_on < VLED_BLINK_STEP_MS || *delay_off < VLED_BLINK_STEP_MS)
		return -EINVAL;

	*delay_on = rounddown(*delay_on, VLED_BLINK_STEP_MS);
	*delay_off = rounddown(*delay_off, VLED_BLINK_STEP_MS);

	mutex_lock(&chip->lock);
	chip->blink_on_ms[ch->reg] = *delay_on;
	chip->blink_off_ms[ch->reg] = *delay_off;
	if (!chip->pwm[ch->reg])
		chip->pwm[ch->reg] = cdev->max_brightness;
	vled_write(chip);
	mutex_unlock(&chip->lock);
	return 0;
}

static int vled_regs_show(struct seq_file *s, void *unused)
{
	struct vled_chip *chip = s->private;
	unsigned int i;

	mutex_lock(&chip->lock);
	for (i = 0; i < VLED_CHANNELS; i++)
		seq_printf(s, "ch%u pwm %3u blink %4u/%4u ms\n", i, chip->pwm[i],
			   chip->blink_on_ms[i], chip->blink_off_ms[i]);
	seq_printf(s, "bus writes %u\n", chip->writes);
	mutex_unlock(&chip->lock);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(vled_regs);

static void vled_debugfs_remove(void *data)
{
	debugfs_remove_recursive(data);
}

/* Register one LED described by a child firmware node. */
static int vled_add_channel(struct vled_chip *chip,
			    struct fwnode_handle *child)
{
	struct led_init_data init = { .fwnode = child };
	struct vled_channel *ch;
	u32 reg;
	int ret;

	ret = fwnode_property_read_u32(child, "reg", &reg);
	if (ret || reg >= VLED_CHANNELS)
		return dev_err_probe(chip->dev, -EINVAL,
				     "%pfwP: invalid reg\n", child);
	ch = &chip->ch[reg];
	if (ch->chip)
		return dev_err_probe(chip->dev, -EINVAL,
				     "%pfwP: duplicate reg %u\n", child, reg);
	ch->chip = chip;
	ch->reg = reg;

	ch->cdev.max_brightness = LED_FULL;	/* overridden by max-brightness */
	ch->cdev.brightness_set_blocking = vled_brightness_set;
	ch->cdev.brightness_get = vled_brightness_get;
	ch->cdev.blink_set = vled_blink_set;
	/* The core turns LEDs off on suspend and restores them on resume. */
	ch->cdev.flags = LED_CORE_SUSPENDRESUME;

	ret = devm_led_classdev_register_ext(chip->dev, &ch->cdev, &init);
	if (ret)
		return dev_err_probe(chip->dev, ret, "%pfwP: register failed\n",
				     child);
	/*
	 * Work-around for 7.3.8: led_classdev_register_ext() attaches the
	 * fwnode with device_set_node() AFTER device_add(), so a software
	 * node gets no reference when the class device is added
	 * (software_node_notify() saw no fwnode) but loses one when it is
	 * deleted (software_node_notify_remove() in device_del()). Without
	 * this get, unregistering the board frees the node twice (KASAN
	 * slab-use-after-free). DT and ACPI nodes are not affected.
	 */
	if (is_software_node(child))
		fwnode_handle_get(child);
	dev_info(chip->dev, "channel %u registered as %s\n", reg,
		 dev_name(ch->cdev.dev));
	return 0;
}

static int vled_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct vled_chip *chip;
	int ret;

	chip = devm_kzalloc(dev, sizeof(*chip), GFP_KERNEL);
	if (!chip)
		return -ENOMEM;
	chip->dev = dev;
	ret = devm_mutex_init(dev, &chip->lock);
	if (ret)
		return ret;
	platform_set_drvdata(pdev, chip);

	if (!device_get_child_node_count(dev))
		return dev_err_probe(dev, -ENODEV, "no LED child nodes\n");

	/* The _scoped iterator drops the fwnode reference on early exit. */
	device_for_each_child_node_scoped(dev, child) {
		ret = vled_add_channel(chip, child);
		if (ret)
			return ret;
	}

	chip->dbg = debugfs_create_dir(dev_name(dev), NULL);
	debugfs_create_file("regs", 0400, chip->dbg, chip, &vled_regs_fops);
	return devm_add_action_or_reset(dev, vled_debugfs_remove, chip->dbg);
}

static const struct of_device_id vled_of_match[] = {
	{ .compatible = "example,vled" },
	{ }
};
MODULE_DEVICE_TABLE(of, vled_of_match);

static const struct platform_device_id vled_ids[] = {
	{ .name = "vled" },
	{ }
};
MODULE_DEVICE_TABLE(platform, vled_ids);

static struct platform_driver vled_driver = {
	.probe		= vled_probe,
	.id_table	= vled_ids,
	.driver		= {
		.name		= "vled",
		.of_match_table	= vled_of_match,
	},
};
module_platform_driver(vled_driver);

MODULE_DESCRIPTION("SDK template: LED class driver (4 channels, hw blink)");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
