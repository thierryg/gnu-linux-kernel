// SPDX-License-Identifier: GPL-2.0
/*
 * vhwmon.c - SDK template: a hardware monitoring (hwmon) driver built on
 * devm_hwmon_device_register_with_info() and struct hwmon_chip_info.
 *
 * Simulated chip: two temperature sensors ("cpu", "board") with max /
 * max_hyst / crit limits and a latched over-temperature alarm, one fan
 * tachometer with a minimum-speed alarm, one PWM output driving the fan,
 * in manual (pwm1_enable=1) or automatic (pwm1_enable=2) mode, and a
 * chip-wide update_interval. The sensor readings are set from debugfs
 * (echo 52000 > /sys/kernel/debug/vhwmon/temp1), as an ADC would deliver
 * them.
 *
 * The hwmon core creates every sysfs attribute of the standard ABI
 * (Documentation/hwmon/sysfs-interface.rst) from the channel tables below,
 * checks permissions through ->is_visible(), converts strings, and
 * serializes the ->read()/->write() callbacks with a per-device mutex
 * (hwmon_lock() takes the same mutex from code outside those callbacks).
 *
 * To turn it into a real driver: make it an i2c_driver (or spi/platform),
 * read registers through regmap in vhwmon_read(), and add an
 * of_match_table/i2c_device_id table.
 */
#include <linux/debugfs.h>
#include <linux/hwmon.h>
#include <linux/minmax.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>

#define VHWMON_NTEMP	2
#define VHWMON_FAN_MAX	3000	/* rpm at pwm = 255 */
#define VHWMON_AUTO_LOW	40000	/* auto mode: pwm 0 at 40 C ... */

struct vhwmon {
	struct device *dev;		/* the platform device       */
	struct device *hwmon;		/* the hwmon class device    */
	/* "registers", protected by the hwmon core's lock (hwmon_lock()) */
	long temp[VHWMON_NTEMP];	/* millidegree Celsius       */
	long temp_max[VHWMON_NTEMP];
	long temp_hyst[VHWMON_NTEMP];
	long temp_crit[VHWMON_NTEMP];
	bool temp_alarm[VHWMON_NTEMP];	/* latched until below hyst  */
	long fan_min;			/* rpm                       */
	long pwm;			/* 0..255                    */
	long pwm_enable;		/* 1 manual, 2 automatic     */
	long update_interval;		/* ms                        */
	struct dentry *dbg;
};

static const char *const vhwmon_temp_labels[VHWMON_NTEMP] = { "cpu", "board" };

/* ------------------------------------------------------------------ */
/* simulation helpers (called with the hwmon lock held)                */
/* ------------------------------------------------------------------ */

/* Automatic mode: the PWM follows temp1 between 40 C and temp1_max. */
static long vhwmon_pwm(struct vhwmon *vh)
{
	long span = vh->temp_max[0] - VHWMON_AUTO_LOW;

	if (vh->pwm_enable != 2)
		return vh->pwm;
	if (span <= 0)
		return 255;
	return clamp_val((vh->temp[0] - VHWMON_AUTO_LOW) * 255 / span, 0, 255);
}

static long vhwmon_fan_rpm(struct vhwmon *vh)
{
	return vhwmon_pwm(vh) * VHWMON_FAN_MAX / 255;
}

/*
 * Re-evaluate the over-temperature alarm with hysteresis, as the chip's
 * comparator would. Returns true when the alarm changed state; the caller
 * then notifies user space AFTER releasing the hwmon lock (see
 * vhwmon_dbg_temp_set()).
 */
static bool vhwmon_update_alarm(struct vhwmon *vh, int ch)
{
	bool old = vh->temp_alarm[ch];

	if (vh->temp[ch] > vh->temp_max[ch])
		vh->temp_alarm[ch] = true;
	else if (vh->temp[ch] < vh->temp_hyst[ch])
		vh->temp_alarm[ch] = false;
	return old != vh->temp_alarm[ch];
}

/* ------------------------------------------------------------------ */
/* hwmon_ops                                                           */
/* ------------------------------------------------------------------ */

/*
 * Which attributes exist and with which mode. Returning 0 hides one; a
 * real driver checks here what the detected chip variant supports.
 */
static umode_t vhwmon_is_visible(const void *data, enum hwmon_sensor_types type,
				 u32 attr, int channel)
{
	switch (type) {
	case hwmon_chip:
		return attr == hwmon_chip_update_interval ? 0644 : 0;
	case hwmon_temp:
		switch (attr) {
		case hwmon_temp_max:
		case hwmon_temp_max_hyst:
		case hwmon_temp_crit:
			return 0644;
		default:
			return 0444;
		}
	case hwmon_fan:
		return attr == hwmon_fan_min ? 0644 : 0444;
	case hwmon_pwm:
		return 0644;
	default:
		return 0;
	}
}

/*
 * Read one value, in the ABI units: millidegree C, rpm, 0-255, ms. The
 * device is resumed for the access and autosuspends afterwards (sensors
 * behind a powered-down bus or with a clock to gate).
 */
static int vhwmon_read(struct device *dev, enum hwmon_sensor_types type,
		       u32 attr, int ch, long *val)
{
	struct vhwmon *vh = dev_get_drvdata(dev);
	int ret;

	ret = pm_runtime_resume_and_get(vh->dev);
	if (ret)
		return ret;

	ret = 0;
	switch (type) {
	case hwmon_chip:
		*val = vh->update_interval;
		break;
	case hwmon_temp:
		switch (attr) {
		case hwmon_temp_input:
			*val = vh->temp[ch];
			break;
		case hwmon_temp_max:
			*val = vh->temp_max[ch];
			break;
		case hwmon_temp_max_hyst:
			*val = vh->temp_hyst[ch];
			break;
		case hwmon_temp_crit:
			*val = vh->temp_crit[ch];
			break;
		case hwmon_temp_max_alarm:
			*val = vh->temp_alarm[ch];
			break;
		default:
			ret = -EOPNOTSUPP;
		}
		break;
	case hwmon_fan:
		switch (attr) {
		case hwmon_fan_input:
			*val = vhwmon_fan_rpm(vh);
			break;
		case hwmon_fan_min:
			*val = vh->fan_min;
			break;
		case hwmon_fan_min_alarm:
			*val = vhwmon_fan_rpm(vh) < vh->fan_min;
			break;
		default:
			ret = -EOPNOTSUPP;
		}
		break;
	case hwmon_pwm:
		if (attr == hwmon_pwm_input)
			*val = vhwmon_pwm(vh);
		else if (attr == hwmon_pwm_enable)
			*val = vh->pwm_enable;
		else
			ret = -EOPNOTSUPP;
		break;
	default:
		ret = -EOPNOTSUPP;
	}

	pm_runtime_mark_last_busy(vh->dev);
	pm_runtime_put_autosuspend(vh->dev);
	return ret;
}

/* String attributes: only the tempN_label files. */
static int vhwmon_read_string(struct device *dev, enum hwmon_sensor_types type,
			      u32 attr, int ch, const char **str)
{
	if (type != hwmon_temp || attr != hwmon_temp_label)
		return -EOPNOTSUPP;
	*str = vhwmon_temp_labels[ch];
	return 0;
}

/*
 * Write a limit or a control. Validate and clamp to what the hardware
 * register can hold; the hwmon core already parsed the integer.
 */
static int vhwmon_write(struct device *dev, enum hwmon_sensor_types type,
			u32 attr, int ch, long val)
{
	struct vhwmon *vh = dev_get_drvdata(dev);
	int ret;

	ret = pm_runtime_resume_and_get(vh->dev);
	if (ret)
		return ret;

	switch (type) {
	case hwmon_chip:
		vh->update_interval = clamp_val(val, 100, 10000);
		break;
	case hwmon_temp:
		val = clamp_val(val, -55000, 150000);	/* register range */
		if (attr == hwmon_temp_max)
			vh->temp_max[ch] = val;
		else if (attr == hwmon_temp_max_hyst)
			vh->temp_hyst[ch] = val;
		else if (attr == hwmon_temp_crit)
			vh->temp_crit[ch] = val;
		else
			ret = -EOPNOTSUPP;
		/*
		 * New limit: re-evaluate the alarm, but do not notify from
		 * here. ->write() runs under the hwmon core's lock, and
		 * hwmon_notify_event() updates an attached thermal zone, whose
		 * get_temp takes that same lock: a self-deadlock. The new
		 * state is visible at the next read.
		 */
		if (!ret)
			vhwmon_update_alarm(vh, ch);
		break;
	case hwmon_fan:
		if (attr == hwmon_fan_min)
			vh->fan_min = clamp_val(val, 0, VHWMON_FAN_MAX);
		else
			ret = -EOPNOTSUPP;
		break;
	case hwmon_pwm:
		if (attr == hwmon_pwm_input) {
			if (val < 0 || val > 255)
				ret = -EINVAL;
			else if (vh->pwm_enable != 1)
				ret = -EBUSY;	/* automatic mode owns it */
			else
				vh->pwm = val;
		} else if (attr == hwmon_pwm_enable) {
			if (val == 1 || val == 2)
				vh->pwm_enable = val;
			else
				ret = -EINVAL;
		} else {
			ret = -EOPNOTSUPP;
		}
		break;
	default:
		ret = -EOPNOTSUPP;
	}

	pm_runtime_mark_last_busy(vh->dev);
	pm_runtime_put_autosuspend(vh->dev);
	return ret;
}

static const struct hwmon_ops vhwmon_ops = {
	.is_visible	= vhwmon_is_visible,
	.read		= vhwmon_read,
	.read_string	= vhwmon_read_string,
	.write		= vhwmon_write,
};

/* The channel tables: one HWMON_CHANNEL_INFO per sensor type. */
static const struct hwmon_channel_info *const vhwmon_info[] = {
	HWMON_CHANNEL_INFO(chip, HWMON_C_UPDATE_INTERVAL),
	HWMON_CHANNEL_INFO(temp,
			   HWMON_T_INPUT | HWMON_T_MAX | HWMON_T_MAX_HYST |
			   HWMON_T_CRIT | HWMON_T_MAX_ALARM | HWMON_T_LABEL,
			   HWMON_T_INPUT | HWMON_T_MAX | HWMON_T_MAX_HYST |
			   HWMON_T_CRIT | HWMON_T_MAX_ALARM | HWMON_T_LABEL),
	HWMON_CHANNEL_INFO(fan, HWMON_F_INPUT | HWMON_F_MIN | HWMON_F_MIN_ALARM),
	HWMON_CHANNEL_INFO(pwm, HWMON_PWM_INPUT | HWMON_PWM_ENABLE),
	NULL
};

static const struct hwmon_chip_info vhwmon_chip_info = {
	.ops	= &vhwmon_ops,
	.info	= vhwmon_info,
};

/* ------------------------------------------------------------------ */
/* debugfs: the "ADC" feeding the temperature registers                */
/* ------------------------------------------------------------------ */

static int vhwmon_dbg_temp_set(void *data, u64 val, int ch)
{
	struct vhwmon *vh = data;
	bool changed = false;

	/* Outside the hwmon callbacks: take the core's lock explicitly. */
	scoped_guard(hwmon_lock, vh->hwmon) {
		vh->temp[ch] = (long)(s64)val;
		changed = vhwmon_update_alarm(vh, ch);
	}
	/*
	 * Unlocked: sysfs_notify() wakes poll() on tempN_max_alarm, a
	 * KOBJ_CHANGE uevent is sent, and any thermal zone is updated. A
	 * real driver does this from its ALERT interrupt handler.
	 */
	if (changed)
		hwmon_notify_event(vh->hwmon, hwmon_temp, hwmon_temp_max_alarm, ch);
	return 0;
}

static int vhwmon_dbg_temp1_set(void *data, u64 val)
{
	return vhwmon_dbg_temp_set(data, val, 0);
}

static int vhwmon_dbg_temp2_set(void *data, u64 val)
{
	return vhwmon_dbg_temp_set(data, val, 1);
}

DEFINE_DEBUGFS_ATTRIBUTE(vhwmon_temp1_fops, NULL, vhwmon_dbg_temp1_set, "%lld\n");
DEFINE_DEBUGFS_ATTRIBUTE(vhwmon_temp2_fops, NULL, vhwmon_dbg_temp2_set, "%lld\n");

static void vhwmon_debugfs_remove(void *data)
{
	debugfs_remove_recursive(data);
}

/* ------------------------------------------------------------------ */
/* probe and PM                                                        */
/* ------------------------------------------------------------------ */

static int vhwmon_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct vhwmon *vh;
	int ret, i;

	vh = devm_kzalloc(dev, sizeof(*vh), GFP_KERNEL);
	if (!vh)
		return -ENOMEM;
	vh->dev = dev;

	/* Power-on defaults of the "chip". */
	for (i = 0; i < VHWMON_NTEMP; i++) {
		vh->temp[i] = 35000 + 5000 * i;
		vh->temp_max[i] = 70000;
		vh->temp_hyst[i] = 65000;
		vh->temp_crit[i] = 90000;
	}
	vh->fan_min = 600;
	vh->pwm = 128;
	vh->pwm_enable = 1;
	vh->update_interval = 1000;

	/* Runtime PM: suspend 200 ms after the last sysfs access. */
	pm_runtime_set_autosuspend_delay(dev, 200);
	pm_runtime_use_autosuspend(dev);
	ret = devm_pm_runtime_enable(dev);
	if (ret)
		return ret;

	/*
	 * The name ("vhwmon") is what sensors(1) prints and what libsensors
	 * matches in its configuration: no '-', '*', space or newline.
	 */
	vh->hwmon = devm_hwmon_device_register_with_info(dev, "vhwmon", vh,
							 &vhwmon_chip_info,
							 NULL);
	if (IS_ERR(vh->hwmon))
		return dev_err_probe(dev, PTR_ERR(vh->hwmon),
				     "hwmon registration failed\n");

	vh->dbg = debugfs_create_dir("vhwmon", NULL);
	debugfs_create_file_unsafe("temp1", 0200, vh->dbg, vh,
				   &vhwmon_temp1_fops);
	debugfs_create_file_unsafe("temp2", 0200, vh->dbg, vh,
				   &vhwmon_temp2_fops);
	ret = devm_add_action_or_reset(dev, vhwmon_debugfs_remove, vh->dbg);
	if (ret)
		return ret;

	dev_info(dev, "registered %s\n", dev_name(vh->hwmon));
	return 0;
}

/* A real chip enters its shutdown/standby mode here. */
static int vhwmon_runtime_suspend(struct device *dev)
{
	dev_dbg(dev, "standby\n");
	return 0;
}

static int vhwmon_runtime_resume(struct device *dev)
{
	dev_dbg(dev, "conversion mode\n");
	return 0;
}

static DEFINE_RUNTIME_DEV_PM_OPS(vhwmon_pm_ops, vhwmon_runtime_suspend,
				 vhwmon_runtime_resume, NULL);

static const struct of_device_id vhwmon_of_match[] = {
	{ .compatible = "example,vhwmon" },
	{ }
};
MODULE_DEVICE_TABLE(of, vhwmon_of_match);

static const struct platform_device_id vhwmon_ids[] = {
	{ .name = "vhwmon" },
	{ }
};
MODULE_DEVICE_TABLE(platform, vhwmon_ids);

static struct platform_driver vhwmon_driver = {
	.probe		= vhwmon_probe,
	.id_table	= vhwmon_ids,
	.driver		= {
		.name		= "vhwmon",
		.of_match_table	= vhwmon_of_match,
		.pm		= pm_ptr(&vhwmon_pm_ops),
	},
};

/*
 * Lab only: create the device firmware would describe. A real driver
 * uses module_platform_driver() or module_i2c_driver() instead.
 */
static struct platform_device *vhwmon_pdev;

static int __init vhwmon_init(void)
{
	int ret;

	ret = platform_driver_register(&vhwmon_driver);
	if (ret)
		return ret;
	vhwmon_pdev = platform_device_register_simple("vhwmon",
						      PLATFORM_DEVID_NONE,
						      NULL, 0);
	if (IS_ERR(vhwmon_pdev)) {
		platform_driver_unregister(&vhwmon_driver);
		return PTR_ERR(vhwmon_pdev);
	}
	return 0;
}

static void __exit vhwmon_exit(void)
{
	platform_device_unregister(vhwmon_pdev);
	platform_driver_unregister(&vhwmon_driver);
}

module_init(vhwmon_init);
module_exit(vhwmon_exit);

MODULE_DESCRIPTION("SDK template: hwmon temperature/fan/pwm sensor");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
