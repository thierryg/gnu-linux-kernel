// SPDX-License-Identifier: GPL-2.0
/*
 * vrtc.c - SDK template: a real-time clock driver on the RTC class.
 *
 * The "hardware" is the most common SoC RTC design: a 32-bit seconds
 * counter that keeps running (on a backup battery) plus one alarm compare
 * register that raises an interrupt when counter == alarm. It is emulated
 * with the system clock and a timer_list:
 *   counter   = ktime_get_real_seconds() + offset   (offset set by set_time)
 *   alarm irq = a timer armed at (alarm - counter) seconds
 * plus a calibration register (read_offset/set_offset, in ppb).
 *
 * The RTC core does everything else: /dev/rtcN and its ioctls, the sysfs
 * class (date, time, since_epoch, wakealarm, offset, range...), /proc for
 * rtc0, update interrupts (UIE) emulated with the alarm, periodic
 * interrupts with an hrtimer, hctosys/systohc, range checking and
 * conversions between struct rtc_time and seconds.
 * The core serializes all rtc_class_ops calls with rtc->ops_lock.
 */
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/rtc.h>
#include <linux/seq_file.h>
#include <linux/spinlock.h>
#include <linux/timer.h>

struct vrtc {
	struct rtc_device *rtc;
	struct timer_list alarm_timer;	/* the alarm comparator + IRQ line */
	/* Protects the "registers" against the alarm timer callback. */
	spinlock_t lock;
	s64 offset;			/* counter - system time, seconds  */
	u32 alarm;			/* ALARM compare register          */
	bool alarm_en;			/* ALARM interrupt enable bit      */
	long calib_ppb;			/* calibration register            */
	unsigned int alarm_irqs;	/* statistics for .proc            */
};

/* Read the 32-bit COUNTER register. */
static u32 vrtc_read_counter(struct vrtc *vr)
{
	return (u32)(ktime_get_real_seconds() + vr->offset);
}

/* (Re)arm the comparator: fire when COUNTER reaches ALARM. */
static void vrtc_arm_alarm(struct vrtc *vr)
{
	u32 now = vrtc_read_counter(vr);
	unsigned long delta = vr->alarm > now ? vr->alarm - now : 0;

	if (vr->alarm_en)
		mod_timer(&vr->alarm_timer, jiffies + delta * HZ);
	else
		timer_delete(&vr->alarm_timer);
}

/* The "alarm interrupt handler". */
static void vrtc_alarm_fn(struct timer_list *t)
{
	struct vrtc *vr = timer_container_of(vr, t, alarm_timer);
	unsigned long flags;

	spin_lock_irqsave(&vr->lock, flags);
	vr->alarm_en = false;	/* one-shot, like most RTC alarms */
	vr->alarm_irqs++;
	spin_unlock_irqrestore(&vr->lock, flags);

	/*
	 * Tell the core: 1 event, alarm flag + "an interrupt happened". The
	 * core wakes readers of /dev/rtcN, runs its timerqueue (UIE, rtcwake,
	 * alarmtimers) and reprograms the next alarm through .set_alarm.
	 */
	rtc_update_irq(vr->rtc, 1, RTC_AF | RTC_IRQF);
}

/* ------------------------------------------------------------------ */
/* rtc_class_ops                                                       */
/* ------------------------------------------------------------------ */

/* RTC_RD_TIME, sysfs date/time, hctosys. Fill tm from the counter. */
static int vrtc_read_time(struct device *dev, struct rtc_time *tm)
{
	struct vrtc *vr = dev_get_drvdata(dev);

	rtc_time64_to_tm(vrtc_read_counter(vr), tm);
	return 0;
}

/*
 * RTC_SET_TIME, hwclock --systohc, NTP sync (systohc). The core has
 * validated tm and checked it against range_min/range_max.
 */
static int vrtc_set_time(struct device *dev, struct rtc_time *tm)
{
	struct vrtc *vr = dev_get_drvdata(dev);
	unsigned long flags;

	spin_lock_irqsave(&vr->lock, flags);
	vr->offset = rtc_tm_to_time64(tm) - ktime_get_real_seconds();
	vrtc_arm_alarm(vr);	/* the distance to the alarm changed */
	spin_unlock_irqrestore(&vr->lock, flags);
	return 0;
}

/* RTC_ALM_READ / RTC_WKALM_RD: report ALARM and its enable bit. */
static int vrtc_read_alarm(struct device *dev, struct rtc_wkalrm *alrm)
{
	struct vrtc *vr = dev_get_drvdata(dev);
	unsigned long flags;

	spin_lock_irqsave(&vr->lock, flags);
	rtc_time64_to_tm(vr->alarm, &alrm->time);
	alrm->enabled = vr->alarm_en;
	alrm->pending = timer_pending(&vr->alarm_timer) ? 0 : vr->alarm_en;
	spin_unlock_irqrestore(&vr->lock, flags);
	return 0;
}

/*
 * Program ALARM. Called by the core for RTC_WKALM_SET/RTC_ALM_SET, for
 * UIE emulation and for every timer in its timerqueue (rtcwake, alarmtimer).
 */
static int vrtc_set_alarm(struct device *dev, struct rtc_wkalrm *alrm)
{
	struct vrtc *vr = dev_get_drvdata(dev);
	unsigned long flags;

	spin_lock_irqsave(&vr->lock, flags);
	vr->alarm = (u32)rtc_tm_to_time64(&alrm->time);
	vr->alarm_en = alrm->enabled;
	vrtc_arm_alarm(vr);
	spin_unlock_irqrestore(&vr->lock, flags);
	return 0;
}

/* RTC_AIE_ON/OFF and the core's own enabling of the alarm interrupt. */
static int vrtc_alarm_irq_enable(struct device *dev, unsigned int enabled)
{
	struct vrtc *vr = dev_get_drvdata(dev);
	unsigned long flags;

	spin_lock_irqsave(&vr->lock, flags);
	vr->alarm_en = enabled;
	vrtc_arm_alarm(vr);
	spin_unlock_irqrestore(&vr->lock, flags);
	return 0;
}

/* sysfs "offset" (read): calibration in parts per billion. */
static int vrtc_read_offset(struct device *dev, long *offset)
{
	struct vrtc *vr = dev_get_drvdata(dev);

	*offset = READ_ONCE(vr->calib_ppb);
	return 0;
}

/* sysfs "offset" (write): hardware granularity of 100 ppb, +-50000 ppb. */
static int vrtc_set_offset(struct device *dev, long offset)
{
	struct vrtc *vr = dev_get_drvdata(dev);

	if (offset < -50000 || offset > 50000)
		return -ERANGE;
	WRITE_ONCE(vr->calib_ppb, offset / 100 * 100);
	return 0;
}

/* Extra lines in /proc/driver/rtc (only shown for rtc0). */
static int vrtc_proc(struct device *dev, struct seq_file *seq)
{
	struct vrtc *vr = dev_get_drvdata(dev);

	seq_printf(seq, "alarm_irqs\t: %u\n", vr->alarm_irqs);
	return 0;
}

static const struct rtc_class_ops vrtc_ops = {
	.read_time		= vrtc_read_time,
	.set_time		= vrtc_set_time,
	.read_alarm		= vrtc_read_alarm,
	.set_alarm		= vrtc_set_alarm,
	.alarm_irq_enable	= vrtc_alarm_irq_enable,
	.read_offset		= vrtc_read_offset,
	.set_offset		= vrtc_set_offset,
	.proc			= vrtc_proc,
};

/* ------------------------------------------------------------------ */
/* probe                                                               */
/* ------------------------------------------------------------------ */

static void vrtc_stop_timer(void *data)
{
	struct vrtc *vr = data;

	timer_shutdown_sync(&vr->alarm_timer);
}

static int vrtc_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct vrtc *vr;
	int ret;

	vr = devm_kzalloc(dev, sizeof(*vr), GFP_KERNEL);
	if (!vr)
		return -ENOMEM;
	spin_lock_init(&vr->lock);
	timer_setup(&vr->alarm_timer, vrtc_alarm_fn, 0);
	ret = devm_add_action_or_reset(dev, vrtc_stop_timer, vr);
	if (ret)
		return ret;
	platform_set_drvdata(pdev, vr);

	/*
	 * Two-step registration: allocate, describe, then register. The
	 * rtc_device is freed by devm after the driver is unbound.
	 */
	vr->rtc = devm_rtc_allocate_device(dev);
	if (IS_ERR(vr->rtc))
		return PTR_ERR(vr->rtc);

	vr->rtc->ops = &vrtc_ops;
	/* What the 32-bit counter can represent: 1970-01-01 .. 2106-02-07. */
	vr->rtc->range_min = 0;
	vr->rtc->range_max = U32_MAX;
	/* Alarm with 1 s resolution; UIE is emulated by the core with it. */
	set_bit(RTC_FEATURE_ALARM, vr->rtc->features);
	set_bit(RTC_FEATURE_UPDATE_INTERRUPT, vr->rtc->features);
	set_bit(RTC_FEATURE_CORRECTION, vr->rtc->features);

	/* The alarm can wake the system: creates sysfs "wakealarm". */
	device_init_wakeup(dev, true);

	ret = devm_rtc_register_device(vr->rtc);
	if (ret) {
		device_init_wakeup(dev, false);
		return ret;
	}
	/* The core logs "registered as rtcN" itself. */
	return 0;
}

static void vrtc_remove(struct platform_device *pdev)
{
	device_init_wakeup(&pdev->dev, false);
}

/*
 * System sleep: if the alarm is armed and wakeup is enabled, a real driver
 * calls enable_irq_wake(irq) here (disable_irq_wake() in resume).
 */
static int vrtc_suspend(struct device *dev)
{
	if (device_may_wakeup(dev))
		dev_dbg(dev, "alarm armed as wakeup source\n");
	return 0;
}

static int vrtc_resume(struct device *dev)
{
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(vrtc_pm_ops, vrtc_suspend, vrtc_resume);

static const struct of_device_id vrtc_of_match[] = {
	{ .compatible = "example,vrtc" },
	{ }
};
MODULE_DEVICE_TABLE(of, vrtc_of_match);

static struct platform_driver vrtc_driver = {
	.probe	= vrtc_probe,
	.remove	= vrtc_remove,
	.driver	= {
		.name		= "vrtc",
		.of_match_table	= vrtc_of_match,
		.pm		= pm_sleep_ptr(&vrtc_pm_ops),
	},
};

/* Lab only: instantiate the device (DT/ACPI do it on real hardware). */
static struct platform_device *vrtc_pdev;

static int __init vrtc_init(void)
{
	int ret;

	ret = platform_driver_register(&vrtc_driver);
	if (ret)
		return ret;
	vrtc_pdev = platform_device_register_simple("vrtc", PLATFORM_DEVID_NONE,
						    NULL, 0);
	if (IS_ERR(vrtc_pdev)) {
		platform_driver_unregister(&vrtc_driver);
		return PTR_ERR(vrtc_pdev);
	}
	return 0;
}

static void __exit vrtc_exit(void)
{
	platform_device_unregister(vrtc_pdev);
	platform_driver_unregister(&vrtc_driver);
}

module_init(vrtc_init);
module_exit(vrtc_exit);

MODULE_DESCRIPTION("SDK template: RTC class driver with alarm and offset");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
MODULE_ALIAS("platform:vrtc");
