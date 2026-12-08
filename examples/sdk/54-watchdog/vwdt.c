// SPDX-License-Identifier: GPL-2.0
/*
 * vwdt.c - SDK template: a watchdog driver on the watchdog core.
 *
 * The "hardware" is a down-counter emulated by two hrtimers:
 *   - expiry:     fires `timeout` seconds after the last start/ping. A real
 *                 watchdog resets the board here; vwdt logs the event, bumps
 *                 a counter and, if reset_on_expiry=1, really restarts;
 *   - pretimeout: fires `pretimeout` seconds BEFORE expiry and calls
 *                 watchdog_notify_pretimeout() (the governor then panics or
 *                 just logs, see /sys/class/watchdog/watchdogN/).
 * A "reset cause" survives unbinding (a static variable standing in for the
 * SoC's reset-status register) and is reported as WDIOF_CARDRESET in
 * bootstatus by the next instance.
 *
 * The watchdog core provides /dev/watchdogN (and /dev/watchdog for the
 * first device), the WDIOC_* ioctls, magic close, nowayout, the sysfs class
 * and, if needed, kernel-side pinging (max_hw_heartbeat_ms, WDOG_HW_RUNNING).
 * The driver only implements the hardware operations below. The core
 * serializes them with its own mutex (wd_data->lock).
 */
#include <linux/hrtimer.h>
#include <linux/ktime.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/pm.h>
#include <linux/reboot.h>
#include <linux/sysfs.h>
#include <linux/watchdog.h>

#define VWDT_DEFAULT_TIMEOUT	10	/* seconds */
#define VWDT_MAX_TIMEOUT	3600

static unsigned int timeout;	/* 0: firmware "timeout-sec" or default */
module_param(timeout, uint, 0444);
MODULE_PARM_DESC(timeout, "Initial timeout in seconds (0 = default)");

static bool nowayout = WATCHDOG_NOWAYOUT;	/* Kconfig default */
module_param(nowayout, bool, 0444);
MODULE_PARM_DESC(nowayout, "Watchdog cannot be stopped once started");

static bool reset_on_expiry;
module_param(reset_on_expiry, bool, 0644);
MODULE_PARM_DESC(reset_on_expiry, "Really restart the machine on expiry");

/* Survives unbind/rebind like a reset-status register would. */
static atomic_t vwdt_reset_cause = ATOMIC_INIT(0);

struct vwdt {
	struct watchdog_device wdd;
	struct hrtimer expiry;		/* the counter reaching zero */
	struct hrtimer pretimeout;	/* the early-warning comparator */
	atomic_t expirations;		/* statistics, shown in sysfs */
	atomic_t pings;
};

/* ------------------------------------------------------------------ */
/* "Hardware" helpers                                                  */
/* ------------------------------------------------------------------ */

/* Reload the counter: (re)arm both comparators from now. */
static void vwdt_hw_reload(struct vwdt *vw)
{
	struct watchdog_device *wdd = &vw->wdd;

	hrtimer_start(&vw->expiry, ktime_set(wdd->timeout, 0),
		      HRTIMER_MODE_REL);
	if (wdd->pretimeout)
		hrtimer_start(&vw->pretimeout,
			      ktime_set(wdd->timeout - wdd->pretimeout, 0),
			      HRTIMER_MODE_REL);
	else
		hrtimer_cancel(&vw->pretimeout);
}

static void vwdt_hw_disable(struct vwdt *vw)
{
	hrtimer_cancel(&vw->pretimeout);
	hrtimer_cancel(&vw->expiry);
}

/* Counter reached zero: on real hardware the SoC is reset right now. */
static enum hrtimer_restart vwdt_expiry_fn(struct hrtimer *t)
{
	struct vwdt *vw = container_of(t, struct vwdt, expiry);

	atomic_inc(&vw->expirations);
	atomic_set(&vwdt_reset_cause, 1);
	dev_emerg(vw->wdd.parent, "watchdog expired: the board would reset now\n");
	if (reset_on_expiry)
		emergency_restart();
	return HRTIMER_NORESTART;
}

/* Early warning: let the governor act (panic, or noop = log only). */
static enum hrtimer_restart vwdt_pretimeout_fn(struct hrtimer *t)
{
	struct vwdt *vw = container_of(t, struct vwdt, pretimeout);

	watchdog_notify_pretimeout(&vw->wdd);
	return HRTIMER_NORESTART;
}

/* ------------------------------------------------------------------ */
/* watchdog_ops                                                        */
/* ------------------------------------------------------------------ */

/* Mandatory. Called on open() of /dev/watchdogN and WDIOS_ENABLECARD. */
static int vwdt_start(struct watchdog_device *wdd)
{
	struct vwdt *vw = watchdog_get_drvdata(wdd);

	vwdt_hw_reload(vw);
	dev_dbg(wdd->parent, "started, timeout %us\n", wdd->timeout);
	return 0;
}

/*
 * Optional. Called on magic close ('V' written before close()) and
 * WDIOS_DISABLECARD. Without .stop the core must ping the hardware itself
 * forever after the device is closed (WDOG_HW_RUNNING).
 */
static int vwdt_stop(struct watchdog_device *wdd)
{
	struct vwdt *vw = watchdog_get_drvdata(wdd);

	vwdt_hw_disable(vw);
	dev_dbg(wdd->parent, "stopped\n");
	return 0;
}

/* Optional (the core falls back to .start). write() or WDIOC_KEEPALIVE. */
static int vwdt_ping(struct watchdog_device *wdd)
{
	struct vwdt *vw = watchdog_get_drvdata(wdd);

	atomic_inc(&vw->pings);
	vwdt_hw_reload(vw);
	return 0;
}

/*
 * WDIOC_SETTIMEOUT. The core has already checked min/max_timeout. The
 * driver stores the value it actually programmed (hardware granularity)
 * and must reload the counter if the watchdog is running.
 */
static int vwdt_set_timeout(struct watchdog_device *wdd, unsigned int t)
{
	struct vwdt *vw = watchdog_get_drvdata(wdd);

	wdd->timeout = t;
	if (wdd->pretimeout >= t)	/* the core does the same check */
		wdd->pretimeout = 0;
	if (watchdog_active(wdd))
		vwdt_hw_reload(vw);
	return 0;
}

/* WDIOC_SETPRETIMEOUT: seconds before expiry, 0 disables it. */
static int vwdt_set_pretimeout(struct watchdog_device *wdd, unsigned int t)
{
	struct vwdt *vw = watchdog_get_drvdata(wdd);

	wdd->pretimeout = t;
	if (watchdog_active(wdd))
		vwdt_hw_reload(vw);
	return 0;
}

/* WDIOC_GETTIMELEFT and sysfs "timeleft": read the counter. */
static unsigned int vwdt_get_timeleft(struct watchdog_device *wdd)
{
	struct vwdt *vw = watchdog_get_drvdata(wdd);
	ktime_t left = hrtimer_get_remaining(&vw->expiry);

	return left > 0 ? DIV_ROUND_UP_ULL(ktime_to_ns(left), NSEC_PER_SEC) : 0;
}

static const struct watchdog_info vwdt_info = {
	.identity	= "SDK virtual watchdog",
	.options	= WDIOF_SETTIMEOUT | WDIOF_KEEPALIVEPING |
			  WDIOF_MAGICCLOSE | WDIOF_PRETIMEOUT | WDIOF_CARDRESET,
	.firmware_version = 1,
};

static const struct watchdog_ops vwdt_ops = {
	.owner		= THIS_MODULE,
	.start		= vwdt_start,
	.stop		= vwdt_stop,
	.ping		= vwdt_ping,
	.set_timeout	= vwdt_set_timeout,
	.set_pretimeout	= vwdt_set_pretimeout,
	.get_timeleft	= vwdt_get_timeleft,
};

/* ------------------------------------------------------------------ */
/* Extra sysfs attributes in /sys/class/watchdog/watchdogN/ (wdd.groups) */
/* ------------------------------------------------------------------ */

static ssize_t expirations_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct watchdog_device *wdd = dev_get_drvdata(dev);
	struct vwdt *vw = watchdog_get_drvdata(wdd);

	return sysfs_emit(buf, "%d\n", atomic_read(&vw->expirations));
}
static DEVICE_ATTR_RO(expirations);

static ssize_t pings_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct watchdog_device *wdd = dev_get_drvdata(dev);
	struct vwdt *vw = watchdog_get_drvdata(wdd);

	return sysfs_emit(buf, "%d\n", atomic_read(&vw->pings));
}
static DEVICE_ATTR_RO(pings);

static struct attribute *vwdt_attrs[] = {
	&dev_attr_expirations.attr,
	&dev_attr_pings.attr,
	NULL
};
ATTRIBUTE_GROUPS(vwdt);

/* ------------------------------------------------------------------ */
/* probe                                                               */
/* ------------------------------------------------------------------ */

/* devm action: no timer may fire after the structure is freed. */
static void vwdt_cancel_timers(void *data)
{
	vwdt_hw_disable(data);
}

static int vwdt_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct watchdog_device *wdd;
	struct vwdt *vw;
	int ret;

	vw = devm_kzalloc(dev, sizeof(*vw), GFP_KERNEL);
	if (!vw)
		return -ENOMEM;

	hrtimer_setup(&vw->expiry, vwdt_expiry_fn, CLOCK_MONOTONIC,
		      HRTIMER_MODE_REL);
	hrtimer_setup(&vw->pretimeout, vwdt_pretimeout_fn, CLOCK_MONOTONIC,
		      HRTIMER_MODE_REL);
	ret = devm_add_action_or_reset(dev, vwdt_cancel_timers, vw);
	if (ret)
		return ret;

	wdd = &vw->wdd;
	wdd->info = &vwdt_info;
	wdd->ops = &vwdt_ops;
	wdd->parent = dev;
	wdd->groups = vwdt_groups;
	wdd->min_timeout = 1;
	wdd->max_timeout = VWDT_MAX_TIMEOUT;
	wdd->timeout = VWDT_DEFAULT_TIMEOUT;
	/* Reset cause read from "hardware" at probe time. */
	if (atomic_xchg(&vwdt_reset_cause, 0))
		wdd->bootstatus = WDIOF_CARDRESET;
	watchdog_set_drvdata(wdd, vw);

	/*
	 * Timeout priority: module parameter, then firmware "timeout-sec"
	 * (DT/ACPI/swnode), then the default set above.
	 */
	ret = watchdog_init_timeout(wdd, timeout, dev);
	if (ret)
		dev_warn(dev, "invalid timeout, using %us\n", wdd->timeout);

	watchdog_set_nowayout(wdd, nowayout);
	/* Stop the hardware on reboot and when the driver is unbound. */
	watchdog_stop_on_reboot(wdd);
	watchdog_stop_on_unregister(wdd);

	platform_set_drvdata(pdev, vw);
	ret = devm_watchdog_register_device(dev, wdd);
	if (ret)
		return ret;	/* the core already logged the reason */

	dev_info(dev, "watchdog%d: timeout %us, nowayout %d, bootstatus 0x%x\n",
		 wdd->id, wdd->timeout, nowayout, wdd->bootstatus);
	return 0;
}

/* ------------------------------------------------------------------ */
/* System sleep: the hardware counter must not run while suspended.     */
/* ------------------------------------------------------------------ */

static int vwdt_suspend(struct device *dev)
{
	struct vwdt *vw = dev_get_drvdata(dev);

	if (watchdog_active(&vw->wdd))
		vwdt_hw_disable(vw);
	return 0;
}

static int vwdt_resume(struct device *dev)
{
	struct vwdt *vw = dev_get_drvdata(dev);

	if (watchdog_active(&vw->wdd))
		vwdt_hw_reload(vw);
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(vwdt_pm_ops, vwdt_suspend, vwdt_resume);

static const struct of_device_id vwdt_of_match[] = {
	{ .compatible = "example,vwdt" },
	{ }
};
MODULE_DEVICE_TABLE(of, vwdt_of_match);

static struct platform_driver vwdt_driver = {
	.probe	= vwdt_probe,
	.driver	= {
		.name		= "vwdt",
		.of_match_table	= vwdt_of_match,
		.pm		= pm_sleep_ptr(&vwdt_pm_ops),
	},
};

/*
 * Self-instantiating for the lab: on real hardware the device comes from
 * DT/ACPI/PCI and this block (and the module_init/exit below) is replaced
 * by module_platform_driver(vwdt_driver).
 */
static struct platform_device *vwdt_pdev;

static int __init vwdt_init(void)
{
	int ret;

	ret = platform_driver_register(&vwdt_driver);
	if (ret)
		return ret;
	vwdt_pdev = platform_device_register_simple("vwdt", PLATFORM_DEVID_NONE,
						    NULL, 0);
	if (IS_ERR(vwdt_pdev)) {
		platform_driver_unregister(&vwdt_driver);
		return PTR_ERR(vwdt_pdev);
	}
	return 0;
}

static void __exit vwdt_exit(void)
{
	platform_device_unregister(vwdt_pdev);
	platform_driver_unregister(&vwdt_driver);
}

module_init(vwdt_init);
module_exit(vwdt_exit);

MODULE_DESCRIPTION("SDK template: watchdog_device driver with pretimeout");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
MODULE_ALIAS("platform:vwdt");
