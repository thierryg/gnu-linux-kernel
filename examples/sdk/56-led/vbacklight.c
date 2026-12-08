// SPDX-License-Identifier: GPL-2.0
/*
 * vbacklight.c - SDK template: a backlight driver.
 *
 * The "hardware" is a PWM-dimmed LED backlight with an enable line: a duty
 * register (0..max) and a power bit. The backlight class provides
 * /sys/class/backlight/<name>/{brightness, actual_brightness,
 * max_brightness, bl_power, type, scale}; user space (or DRM, via
 * the connector's backlight) writes brightness, the class calls
 * .update_status. Real drivers: pwm_bl.c (a PWM consumer),
 * gpio_backlight.c, and per-panel/per-GPU drivers (intel, amdgpu).
 *
 * Firmware binding:
 *	backlight {
 *		compatible = "example,vbacklight";
 *		max-brightness = <255>;
 *		default-brightness = <128>;
 *	};
 */
#include <linux/backlight.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/property.h>

struct vbacklight {
	struct device *dev;
	/* "registers"; the class serializes update_status with ops_lock */
	u32 duty;
	bool enabled;
};

/*
 * Apply props.brightness/props.power to the hardware. backlight_get_
 * brightness() returns 0 when the backlight is powered down or blanked,
 * so a single path handles every state.
 */
static int vbacklight_update_status(struct backlight_device *bl)
{
	struct vbacklight *vb = bl_get_data(bl);
	int brightness = backlight_get_brightness(bl);

	vb->duty = brightness;
	vb->enabled = brightness > 0;
	dev_dbg(vb->dev, "duty %u, enable %d\n", vb->duty, vb->enabled);
	return 0;
}

/* Read back the duty register: sysfs actual_brightness. */
static int vbacklight_get_brightness(struct backlight_device *bl)
{
	struct vbacklight *vb = bl_get_data(bl);

	return vb->enabled ? vb->duty : 0;
}

static const struct backlight_ops vbacklight_ops = {
	/* The class sets brightness 0 on suspend and restores it on resume. */
	.options	= BL_CORE_SUSPENDRESUME,
	.update_status	= vbacklight_update_status,
	.get_brightness	= vbacklight_get_brightness,
};

static int vbacklight_probe(struct platform_device *pdev)
{
	struct backlight_properties props = { };
	struct device *dev = &pdev->dev;
	struct backlight_device *bl;
	struct vbacklight *vb;
	u32 max = 255, def;

	vb = devm_kzalloc(dev, sizeof(*vb), GFP_KERNEL);
	if (!vb)
		return -ENOMEM;
	vb->dev = dev;

	device_property_read_u32(dev, "max-brightness", &max);
	def = max;
	device_property_read_u32(dev, "default-brightness", &def);
	if (!max || def > max)
		return dev_err_probe(dev, -EINVAL, "bad brightness properties\n");

	props.type = BACKLIGHT_RAW;	/* direct hardware control */
	props.scale = BACKLIGHT_SCALE_LINEAR;
	props.max_brightness = max;
	props.brightness = def;
	props.power = BACKLIGHT_POWER_ON;

	bl = devm_backlight_device_register(dev, dev_name(dev), dev, vb,
					    &vbacklight_ops, &props);
	if (IS_ERR(bl))
		return dev_err_probe(dev, PTR_ERR(bl), "register failed\n");
	platform_set_drvdata(pdev, bl);

	/* Program the initial state: the class does not do it for us. */
	backlight_update_status(bl);
	dev_info(dev, "max %u, default %u\n", max, def);
	return 0;
}

/* Turn the light off when the system shuts down or the driver unbinds. */
static void vbacklight_shutdown(struct platform_device *pdev)
{
	struct backlight_device *bl = platform_get_drvdata(pdev);

	bl->props.power = BACKLIGHT_POWER_OFF;
	backlight_update_status(bl);
}

static const struct of_device_id vbacklight_of_match[] = {
	{ .compatible = "example,vbacklight" },
	{ }
};
MODULE_DEVICE_TABLE(of, vbacklight_of_match);

static const struct platform_device_id vbacklight_ids[] = {
	{ .name = "vbacklight" },
	{ }
};
MODULE_DEVICE_TABLE(platform, vbacklight_ids);

static struct platform_driver vbacklight_driver = {
	.probe		= vbacklight_probe,
	.remove		= vbacklight_shutdown,
	.shutdown	= vbacklight_shutdown,
	.id_table	= vbacklight_ids,
	.driver		= {
		.name		= "vbacklight",
		.of_match_table	= vbacklight_of_match,
	},
};
module_platform_driver(vbacklight_driver);

MODULE_DESCRIPTION("SDK template: backlight class driver");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
