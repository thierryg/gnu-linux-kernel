// SPDX-License-Identifier: GPL-2.0
/*
 * vpwm.c - SDK template: a PWM controller (pwm_chip provider) using the
 * waveform callbacks.
 *
 * The "hardware" has VPWM_CHANNELS channels clocked at 10 MHz (100 ns per
 * tick). Each channel has three 16-bit registers: PERIOD, DUTY and OFFSET
 * (position of the rising edge inside the period), all in ticks. PERIOD = 0
 * disables the channel (output low).
 *
 * The driver implements the four waveform callbacks (since 6.13):
 *   round_waveform_tohw   ns -> register values (rounding down, as the
 *                         API requires; return 1 if it had to round up)
 *   round_waveform_fromhw register values -> ns
 *   write_waveform        program the registers
 *   read_waveform         read them back
 * From these the PWM core derives the legacy .apply/.get_state behavior
 * (pwm_apply_might_sleep(), sysfs export) AND the character device
 * /dev/pwmchipN with its PWM_IOCTL_* (6.17). A driver for hardware that
 * cannot do offsets implements .apply/.get_state instead.
 * The core serializes all callbacks of a chip (chip->nonatomic_lock).
 */
#include <linux/debugfs.h>
#include <linux/math64.h>
#include <linux/minmax.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/pwm.h>
#include <linux/seq_file.h>

#define VPWM_CHANNELS	4
#define VPWM_CLK_HZ	10000000UL	/* 100 ns per tick */
#define VPWM_MAX_TICKS	0xffff

/* The hardware representation of one waveform (pwm_ops.sizeof_wfhw). */
struct vpwm_wfhw {
	u16 period;
	u16 duty;
	u16 offset;
};

struct vpwm {
	struct device *dev;
	struct mutex lock;	/* "register" access (core lock + debugfs) */
	struct vpwm_wfhw regs[VPWM_CHANNELS];
	unsigned int writes;
	struct dentry *dbg;
};

static struct vpwm *to_vpwm(struct pwm_chip *chip)
{
	return pwmchip_get_drvdata(chip);
}

/* ns -> ticks, rounding down and saturating at the counter width. */
static u16 vpwm_ns_to_ticks(u64 ns)
{
	return min_t(u64, mul_u64_u32_div(ns, VPWM_CLK_HZ, NSEC_PER_SEC),
		     VPWM_MAX_TICKS);
}

/*
 * Requested waveform -> register values. Rules (see pwm_round_waveform_
 * might_sleep()): round every value down to what the hardware can do; if
 * the period is too short to be represented, use the smallest possible
 * one and return 1. period_length_ns == 0 means "disabled".
 */
static int vpwm_round_waveform_tohw(struct pwm_chip *chip,
				    struct pwm_device *pwm,
				    const struct pwm_waveform *wf, void *_wfhw)
{
	struct vpwm_wfhw *wfhw = _wfhw;
	int ret = 0;

	if (!wf->period_length_ns) {
		*wfhw = (struct vpwm_wfhw){ };
		return 0;
	}
	wfhw->period = vpwm_ns_to_ticks(wf->period_length_ns);
	if (!wfhw->period) {
		wfhw->period = 1;	/* shortest period: round up */
		ret = 1;
	}
	wfhw->duty = min(vpwm_ns_to_ticks(wf->duty_length_ns), wfhw->period);
	wfhw->offset = vpwm_ns_to_ticks(wf->duty_offset_ns);
	if (wfhw->offset >= wfhw->period)
		wfhw->offset = 0;
	return ret;
}

/* Register values -> ns (exact, rounding up the division). */
static int vpwm_round_waveform_fromhw(struct pwm_chip *chip,
				      struct pwm_device *pwm,
				      const void *_wfhw,
				      struct pwm_waveform *wf)
{
	const struct vpwm_wfhw *wfhw = _wfhw;

	wf->period_length_ns = DIV_ROUND_UP_ULL((u64)wfhw->period * NSEC_PER_SEC,
						VPWM_CLK_HZ);
	wf->duty_length_ns = DIV_ROUND_UP_ULL((u64)wfhw->duty * NSEC_PER_SEC,
					      VPWM_CLK_HZ);
	wf->duty_offset_ns = DIV_ROUND_UP_ULL((u64)wfhw->offset * NSEC_PER_SEC,
					      VPWM_CLK_HZ);
	return 0;
}

/* Program a channel. Real hardware: write PERIOD last or latch a shadow. */
static int vpwm_write_waveform(struct pwm_chip *chip, struct pwm_device *pwm,
			       const void *_wfhw)
{
	struct vpwm *vp = to_vpwm(chip);

	mutex_lock(&vp->lock);
	vp->regs[pwm->hwpwm] = *(const struct vpwm_wfhw *)_wfhw;
	vp->writes++;
	mutex_unlock(&vp->lock);
	return 0;
}

/* Read a channel back (initial state at registration, sysfs, GETWF). */
static int vpwm_read_waveform(struct pwm_chip *chip, struct pwm_device *pwm,
			      void *_wfhw)
{
	struct vpwm *vp = to_vpwm(chip);

	mutex_lock(&vp->lock);
	*(struct vpwm_wfhw *)_wfhw = vp->regs[pwm->hwpwm];
	mutex_unlock(&vp->lock);
	return 0;
}

/*
 * A consumer (pwm_get, sysfs export, PWM_IOCTL_REQUEST) takes a channel:
 * power the controller. Sleeping is allowed (chip->atomic is false).
 */
static int vpwm_request(struct pwm_chip *chip, struct pwm_device *pwm)
{
	return pm_runtime_resume_and_get(pwmchip_parent(chip));
}

static void vpwm_free(struct pwm_chip *chip, struct pwm_device *pwm)
{
	struct device *dev = pwmchip_parent(chip);

	pm_runtime_mark_last_busy(dev);
	pm_runtime_put_autosuspend(dev);
}

static const struct pwm_ops vpwm_ops = {
	.request		= vpwm_request,
	.free			= vpwm_free,
	.sizeof_wfhw		= sizeof(struct vpwm_wfhw),
	.round_waveform_tohw	= vpwm_round_waveform_tohw,
	.round_waveform_fromhw	= vpwm_round_waveform_fromhw,
	.read_waveform		= vpwm_read_waveform,
	.write_waveform		= vpwm_write_waveform,
};

static int vpwm_regs_show(struct seq_file *s, void *unused)
{
	struct vpwm *vp = s->private;
	unsigned int i;

	mutex_lock(&vp->lock);
	for (i = 0; i < VPWM_CHANNELS; i++)
		seq_printf(s, "ch%u PERIOD %5u DUTY %5u OFFSET %5u (ticks)\n", i,
			   vp->regs[i].period, vp->regs[i].duty,
			   vp->regs[i].offset);
	seq_printf(s, "writes %u\n", vp->writes);
	mutex_unlock(&vp->lock);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(vpwm_regs);

static void vpwm_debugfs_remove(void *data)
{
	debugfs_remove_recursive(data);
}

/* ------------------------------------------------------------------ */
/* Runtime PM: registers are kept in memory, a real chip gates a clock */
/* ------------------------------------------------------------------ */

static int vpwm_runtime_suspend(struct device *dev)
{
	dev_dbg(dev, "clock off\n");
	return 0;
}

static int vpwm_runtime_resume(struct device *dev)
{
	dev_dbg(dev, "clock on\n");
	return 0;
}

static DEFINE_RUNTIME_DEV_PM_OPS(vpwm_pm_ops, vpwm_runtime_suspend,
				 vpwm_runtime_resume, NULL);

static int vpwm_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct pwm_chip *chip;
	struct vpwm *vp;
	int ret;

	/*
	 * Since 6.9 the pwm_chip is allocated by the core together with the
	 * driver's private data (it embeds a struct device with its own
	 * lifetime): devm_pwmchip_alloc() + pwmchip_get_drvdata().
	 */
	chip = devm_pwmchip_alloc(dev, VPWM_CHANNELS, sizeof(*vp));
	if (IS_ERR(chip))
		return PTR_ERR(chip);
	vp = to_vpwm(chip);
	vp->dev = dev;
	ret = devm_mutex_init(dev, &vp->lock);
	if (ret)
		return ret;
	chip->ops = &vpwm_ops;
	chip->atomic = false;	/* callbacks may sleep */

	pm_runtime_set_autosuspend_delay(dev, 100);
	pm_runtime_use_autosuspend(dev);
	pm_runtime_set_active(dev);
	ret = devm_pm_runtime_enable(dev);
	if (ret)
		return ret;

	/* DT consumers: pwms = <&vpwm CHANNEL PERIOD_NS FLAGS>; (3 cells) */
	ret = devm_pwmchip_add(dev, chip);
	if (ret)
		return dev_err_probe(dev, ret, "cannot add pwm chip\n");
	platform_set_drvdata(pdev, chip);

	vp->dbg = debugfs_create_dir(dev_name(dev), NULL);
	debugfs_create_file("regs", 0400, vp->dbg, vp, &vpwm_regs_fops);
	ret = devm_add_action_or_reset(dev, vpwm_debugfs_remove, vp->dbg);
	if (ret)
		return ret;

	dev_info(dev, "%u channels, %lu Hz clock, pwmchip%u\n", VPWM_CHANNELS,
		 VPWM_CLK_HZ, chip->id);
	return 0;
}

static const struct of_device_id vpwm_of_match[] = {
	{ .compatible = "example,vpwm" },
	{ }
};
MODULE_DEVICE_TABLE(of, vpwm_of_match);

static const struct platform_device_id vpwm_ids[] = {
	{ .name = "vpwm" },
	{ }
};
MODULE_DEVICE_TABLE(platform, vpwm_ids);

static struct platform_driver vpwm_driver = {
	.probe		= vpwm_probe,
	.id_table	= vpwm_ids,
	.driver		= {
		.name		= "vpwm",
		.of_match_table	= vpwm_of_match,
		.pm		= pm_ptr(&vpwm_pm_ops),
	},
};
module_platform_driver(vpwm_driver);

MODULE_DESCRIPTION("SDK template: PWM controller with waveform callbacks");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
MODULE_IMPORT_NS("PWM");
