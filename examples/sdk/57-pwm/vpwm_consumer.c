// SPDX-License-Identifier: GPL-2.0
/*
 * vpwm_consumer.c - SDK template: a PWM consumer (a buzzer).
 *
 * The driver gets the PWM named "buzzer" (DT: pwms = <&vpwm 1 1000000 0>;
 * pwm-names = "buzzer"; built-in board code may use a pwm_lookup table)
 * and exposes:
 *   tone_hz (RW)   0 = silent, else a square wave (50 % duty) at that
 *                  frequency; reading returns the frequency actually
 *                  produced, computed from the state read back.
 *   volume  (RW)   duty cycle in percent of the period (1..50)
 *
 * Shows: devm_pwm_get(), pwm_init_state() (period and polarity from the
 * firmware reference), pwm_set_relative_duty_cycle(), pwm_apply_might_sleep()
 * and pwm_get_state_hw(), a devm action that silences the output on unbind.
 */
#include <linux/math64.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/pwm.h>
#include <linux/sysfs.h>

struct vbuzzer {
	struct pwm_device *pwm;
	struct mutex lock;	/* serializes tone/volume updates */
	unsigned int tone_hz;
	unsigned int volume;	/* percent */
};

/* Compute and apply the state for the current tone and volume. */
static int vbuzzer_apply(struct vbuzzer *bz)
{
	struct pwm_state state;

	pwm_init_state(bz->pwm, &state);	/* polarity, default period */
	if (bz->tone_hz) {
		state.period = DIV_ROUND_CLOSEST_ULL(NSEC_PER_SEC, bz->tone_hz);
		pwm_set_relative_duty_cycle(&state, bz->volume, 100);
		state.enabled = true;
	} else {
		state.duty_cycle = 0;
		state.enabled = false;
	}
	return pwm_apply_might_sleep(bz->pwm, &state);
}

static ssize_t tone_hz_show(struct device *dev, struct device_attribute *attr,
			    char *buf)
{
	struct vbuzzer *bz = dev_get_drvdata(dev);
	struct pwm_state state;
	int ret;

	/*
	 * What the hardware really does: pwm_get_state() would return the
	 * last REQUESTED state; pwm_get_state_hw() reads the driver back
	 * (.read_waveform or .get_state), after its rounding.
	 */
	ret = pwm_get_state_hw(bz->pwm, &state);
	if (ret)
		return ret;
	if (!state.enabled || !state.period)
		return sysfs_emit(buf, "0\n");
	return sysfs_emit(buf, "%llu\n",
			  DIV_ROUND_CLOSEST_ULL(NSEC_PER_SEC, state.period));
}

static ssize_t tone_hz_store(struct device *dev, struct device_attribute *attr,
			     const char *buf, size_t count)
{
	struct vbuzzer *bz = dev_get_drvdata(dev);
	unsigned int hz;
	int ret;

	ret = kstrtouint(buf, 0, &hz);
	if (ret)
		return ret;
	if (hz && (hz < 20 || hz > 20000))	/* audible range */
		return -EINVAL;
	mutex_lock(&bz->lock);
	bz->tone_hz = hz;
	ret = vbuzzer_apply(bz);
	mutex_unlock(&bz->lock);
	return ret ?: count;
}
static DEVICE_ATTR_RW(tone_hz);

static ssize_t volume_show(struct device *dev, struct device_attribute *attr,
			   char *buf)
{
	struct vbuzzer *bz = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%u\n", READ_ONCE(bz->volume));
}

static ssize_t volume_store(struct device *dev, struct device_attribute *attr,
			    const char *buf, size_t count)
{
	struct vbuzzer *bz = dev_get_drvdata(dev);
	unsigned int v;
	int ret;

	ret = kstrtouint(buf, 0, &v);
	if (ret)
		return ret;
	if (v < 1 || v > 50)
		return -EINVAL;
	mutex_lock(&bz->lock);
	bz->volume = v;
	ret = vbuzzer_apply(bz);
	mutex_unlock(&bz->lock);
	return ret ?: count;
}
static DEVICE_ATTR_RW(volume);

static struct attribute *vbuzzer_attrs[] = {
	&dev_attr_tone_hz.attr,
	&dev_attr_volume.attr,
	NULL
};
ATTRIBUTE_GROUPS(vbuzzer);

/* devm action: silence the buzzer before the PWM is released. */
static void vbuzzer_off(void *data)
{
	struct vbuzzer *bz = data;

	bz->tone_hz = 0;
	vbuzzer_apply(bz);
}

static int vbuzzer_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct vbuzzer *bz;
	int ret;

	bz = devm_kzalloc(dev, sizeof(*bz), GFP_KERNEL);
	if (!bz)
		return -ENOMEM;
	ret = devm_mutex_init(dev, &bz->lock);
	if (ret)
		return ret;
	bz->volume = 50;

	/* -EPROBE_DEFER until the provider is registered. */
	bz->pwm = devm_pwm_get(dev, "buzzer");
	if (IS_ERR(bz->pwm))
		return dev_err_probe(dev, PTR_ERR(bz->pwm), "no buzzer PWM\n");

	platform_set_drvdata(pdev, bz);
	ret = vbuzzer_apply(bz);	/* known state: silent */
	if (ret)
		return dev_err_probe(dev, ret, "cannot program PWM\n");
	ret = devm_add_action_or_reset(dev, vbuzzer_off, bz);
	if (ret)
		return ret;

	dev_info(dev, "using %s, default period %llu ns\n", bz->pwm->label,
		 pwm_get_period(bz->pwm));
	return 0;
}

static const struct of_device_id vbuzzer_of_match[] = {
	{ .compatible = "example,vbuzzer" },
	{ }
};
MODULE_DEVICE_TABLE(of, vbuzzer_of_match);

static const struct platform_device_id vbuzzer_ids[] = {
	{ .name = "vpwm-consumer" },
	{ }
};
MODULE_DEVICE_TABLE(platform, vbuzzer_ids);

static struct platform_driver vbuzzer_driver = {
	.probe		= vbuzzer_probe,
	.id_table	= vbuzzer_ids,
	.driver		= {
		.name		= "vpwm-consumer",
		.of_match_table	= vbuzzer_of_match,
		.dev_groups	= vbuzzer_groups,
	},
};
module_platform_driver(vbuzzer_driver);

MODULE_DESCRIPTION("SDK template: PWM consumer (buzzer)");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
MODULE_IMPORT_NS("PWM");
