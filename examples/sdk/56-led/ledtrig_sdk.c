// SPDX-License-Identifier: GPL-2.0
/*
 * ledtrig_sdk.c - SDK template: a custom LED trigger.
 *
 * A trigger is an event source that drives any LED it is attached to:
 *	echo sdk-pulse > /sys/class/leds/<led>/trigger
 * While attached, the trigger adds its own attributes to the LED's sysfs
 * directory (here "pulse", "period_ms" and "count"); they disappear when
 * another trigger is selected. Writing N to "pulse" makes the LED flash N
 * times (period_ms on, period_ms off) from a delayed work item.
 *
 * Shows: struct led_trigger with activate/deactivate, per-LED private data
 * (led_set_trigger_data), trigger attribute groups, led_set_brightness()
 * from a work item, and clean teardown when the trigger or the LED goes away.
 * Simpler event sources (disk, netdev, CPU activity...) only need
 * led_trigger_register_simple() + led_trigger_event()/led_trigger_blink().
 */
#include <linux/leds.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/sysfs.h>
#include <linux/workqueue.h>

struct sdk_pulse {
	struct led_classdev *led;
	struct delayed_work work;
	spinlock_t lock;		/* protects the fields below */
	unsigned int remaining;		/* half-periods left */
	unsigned int period_ms;
	unsigned int count;		/* pulses completed */
};

/* One half-period: toggle the LED, reschedule while pulses remain. */
static void sdk_pulse_work(struct work_struct *work)
{
	struct sdk_pulse *p = container_of(to_delayed_work(work),
					   struct sdk_pulse, work);
	unsigned int remaining, period;

	spin_lock_bh(&p->lock);
	remaining = p->remaining;
	if (remaining) {
		p->remaining--;
		if (!(p->remaining & 1))
			p->count++;
	}
	period = p->period_ms;
	spin_unlock_bh(&p->lock);

	if (!remaining)
		return;
	/* Odd remaining count: LED on. The last half-period leaves it off. */
	led_set_brightness(p->led, (remaining & 1) ?
				   LED_OFF : p->led->max_brightness);
	if (remaining > 1)
		schedule_delayed_work(&p->work, msecs_to_jiffies(period));
}

static ssize_t pulse_store(struct device *dev, struct device_attribute *attr,
			   const char *buf, size_t size)
{
	struct sdk_pulse *p = led_trigger_get_drvdata(dev);
	unsigned int n;
	int ret;

	ret = kstrtouint(buf, 0, &n);
	if (ret)
		return ret;
	if (!n || n > 100)
		return -EINVAL;
	spin_lock_bh(&p->lock);
	p->remaining = 2 * n;
	spin_unlock_bh(&p->lock);
	mod_delayed_work(system_wq, &p->work, 0);
	return size;
}
static DEVICE_ATTR_WO(pulse);

static ssize_t period_ms_show(struct device *dev,
			      struct device_attribute *attr, char *buf)
{
	struct sdk_pulse *p = led_trigger_get_drvdata(dev);

	return sysfs_emit(buf, "%u\n", READ_ONCE(p->period_ms));
}

static ssize_t period_ms_store(struct device *dev,
			       struct device_attribute *attr,
			       const char *buf, size_t size)
{
	struct sdk_pulse *p = led_trigger_get_drvdata(dev);
	unsigned int ms;
	int ret;

	ret = kstrtouint(buf, 0, &ms);
	if (ret)
		return ret;
	if (ms < 10 || ms > 5000)
		return -EINVAL;
	WRITE_ONCE(p->period_ms, ms);
	return size;
}
static DEVICE_ATTR_RW(period_ms);

static ssize_t count_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct sdk_pulse *p = led_trigger_get_drvdata(dev);
	unsigned int c;

	spin_lock_bh(&p->lock);
	c = p->count;
	spin_unlock_bh(&p->lock);
	return sysfs_emit(buf, "%u\n", c);
}
static DEVICE_ATTR_RO(count);

static struct attribute *sdk_pulse_attrs[] = {
	&dev_attr_pulse.attr,
	&dev_attr_period_ms.attr,
	&dev_attr_count.attr,
	NULL
};
ATTRIBUTE_GROUPS(sdk_pulse);

/*
 * The trigger is attached to an LED (echo sdk-pulse > trigger, or
 * linux,default-trigger). Called with the LED's trigger_lock held for
 * writing; returning an error refuses the attachment.
 */
static int sdk_pulse_activate(struct led_classdev *led)
{
	struct sdk_pulse *p;

	p = kzalloc(sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;
	p->led = led;
	p->period_ms = 100;
	spin_lock_init(&p->lock);
	INIT_DELAYED_WORK(&p->work, sdk_pulse_work);
	led_set_trigger_data(led, p);
	led_set_brightness(led, LED_OFF);
	return 0;
}

/*
 * Detached (another trigger chosen, LED or trigger unregistered): stop
 * the work before freeing what it uses. The core removes the attributes.
 */
static void sdk_pulse_deactivate(struct led_classdev *led)
{
	struct sdk_pulse *p = led_get_trigger_data(led);

	cancel_delayed_work_sync(&p->work);
	kfree(p);
}

static struct led_trigger sdk_pulse_trigger = {
	.name		= "sdk-pulse",
	.activate	= sdk_pulse_activate,
	.deactivate	= sdk_pulse_deactivate,
	.groups		= sdk_pulse_groups,
};
/* led_trigger_register() on load, unregister (detaching all LEDs) on unload. */
module_led_trigger(sdk_pulse_trigger);

MODULE_DESCRIPTION("SDK template: LED trigger with per-LED attributes");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
