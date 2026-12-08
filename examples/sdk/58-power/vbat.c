// SPDX-License-Identifier: GPL-2.0
/*
 * vbat.c - SDK template: power_supply class driver for a battery fuel
 * gauge and its charger input (mains adapter).
 *
 * Two power supplies are registered by one platform device:
 *   vbat-ac  type Mains,   property online (writable to simulate a plug)
 *   vbat     type Battery, status/capacity/voltage/current/temp/...
 * "vbat-ac" declares that it supplies "vbat" (supplied_to): when its state
 * changes, power_supply_changed(ac) makes the core call the battery's
 * external_power_changed() callback, which recomputes the charging status.
 *
 * User-space ABI (Documentation/ABI/testing/sysfs-class-power):
 *   /sys/class/power_supply/<name>/{type,status,capacity,online,...}
 *   KOBJ_CHANGE uevents carrying POWER_SUPPLY_* variables
 * capacity and temp are writable here only to drive the simulation; a
 * real gauge reads them from the chip (I2C/SMBus registers).
 *
 * Module parameter tick_ms (0 = off): every tick, capacity moves by 1%
 * (up while charging, down otherwise), like a slow fuel gauge poll.
 */
#include <linux/devm-helpers.h>
#include <linux/err.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/power_supply.h>
#include <linux/property.h>
#include <linux/workqueue.h>

static unsigned int tick_ms;
module_param(tick_ms, uint, 0644);
MODULE_PARM_DESC(tick_ms, "simulation period in ms (0: no simulation)");

struct vbat {
	struct device *dev;
	struct power_supply *ac;
	struct power_supply *bat;
	struct delayed_work poll;
	struct mutex lock;	/* protects the state below */
	bool online;		/* adapter plugged */
	int capacity;		/* percent */
	int temp;		/* tenths of degree Celsius */
};

/* ------------------------------------------------------------------ */
/* Mains adapter                                                       */
/* ------------------------------------------------------------------ */

static const enum power_supply_property vbat_ac_props[] = {
	POWER_SUPPLY_PROP_ONLINE,
};

static int vbat_ac_get_property(struct power_supply *psy,
				enum power_supply_property psp,
				union power_supply_propval *val)
{
	struct vbat *vb = power_supply_get_drvdata(psy);

	if (psp != POWER_SUPPLY_PROP_ONLINE)
		return -EINVAL;
	mutex_lock(&vb->lock);
	val->intval = vb->online;
	mutex_unlock(&vb->lock);
	return 0;
}

static int vbat_ac_set_property(struct power_supply *psy,
				enum power_supply_property psp,
				const union power_supply_propval *val)
{
	struct vbat *vb = power_supply_get_drvdata(psy);

	if (psp != POWER_SUPPLY_PROP_ONLINE)
		return -EINVAL;
	mutex_lock(&vb->lock);
	vb->online = !!val->intval;
	mutex_unlock(&vb->lock);
	/* uevent for vbat-ac + external_power_changed() on vbat */
	power_supply_changed(psy);
	return 0;
}

/* Which properties sysfs exposes as writable (mode 0644). */
static int vbat_ac_property_is_writeable(struct power_supply *psy,
					 enum power_supply_property psp)
{
	return psp == POWER_SUPPLY_PROP_ONLINE;
}

static char *vbat_ac_supplied_to[] = { "vbat" };

static const struct power_supply_desc vbat_ac_desc = {
	.name			= "vbat-ac",
	.type			= POWER_SUPPLY_TYPE_MAINS,
	.properties		= vbat_ac_props,
	.num_properties		= ARRAY_SIZE(vbat_ac_props),
	.get_property		= vbat_ac_get_property,
	.set_property		= vbat_ac_set_property,
	.property_is_writeable	= vbat_ac_property_is_writeable,
};

/* ------------------------------------------------------------------ */
/* Battery                                                             */
/* ------------------------------------------------------------------ */

static const enum power_supply_property vbat_bat_props[] = {
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_HEALTH,
	POWER_SUPPLY_PROP_TECHNOLOGY,
	POWER_SUPPLY_PROP_CAPACITY,
	POWER_SUPPLY_PROP_CAPACITY_LEVEL,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN,
	POWER_SUPPLY_PROP_TEMP,
	POWER_SUPPLY_PROP_SCOPE,
	POWER_SUPPLY_PROP_MODEL_NAME,
	POWER_SUPPLY_PROP_MANUFACTURER,
};

/* Called with vb->lock held. */
static int vbat_status(struct vbat *vb)
{
	if (!vb->online)
		return POWER_SUPPLY_STATUS_DISCHARGING;
	return vb->capacity >= 100 ? POWER_SUPPLY_STATUS_FULL :
				     POWER_SUPPLY_STATUS_CHARGING;
}

static int vbat_capacity_level(int cap)
{
	if (cap >= 100)
		return POWER_SUPPLY_CAPACITY_LEVEL_FULL;
	if (cap >= 50)
		return POWER_SUPPLY_CAPACITY_LEVEL_HIGH;
	if (cap >= 15)
		return POWER_SUPPLY_CAPACITY_LEVEL_NORMAL;
	if (cap >= 5)
		return POWER_SUPPLY_CAPACITY_LEVEL_LOW;
	return POWER_SUPPLY_CAPACITY_LEVEL_CRITICAL;
}

/*
 * get_property: called for every sysfs read and every uevent (which reads
 * all properties). Units are fixed by the ABI: uV, uA, uAh, 0.1 degC.
 */
static int vbat_bat_get_property(struct power_supply *psy,
				 enum power_supply_property psp,
				 union power_supply_propval *val)
{
	struct vbat *vb = power_supply_get_drvdata(psy);
	int ret = 0;

	mutex_lock(&vb->lock);
	switch (psp) {
	case POWER_SUPPLY_PROP_STATUS:
		val->intval = vbat_status(vb);
		break;
	case POWER_SUPPLY_PROP_PRESENT:
		val->intval = 1;
		break;
	case POWER_SUPPLY_PROP_HEALTH:
		val->intval = vb->temp > 550 ? POWER_SUPPLY_HEALTH_OVERHEAT :
					       POWER_SUPPLY_HEALTH_GOOD;
		break;
	case POWER_SUPPLY_PROP_TECHNOLOGY:
		val->intval = POWER_SUPPLY_TECHNOLOGY_LION;
		break;
	case POWER_SUPPLY_PROP_CAPACITY:
		val->intval = vb->capacity;
		break;
	case POWER_SUPPLY_PROP_CAPACITY_LEVEL:
		val->intval = vbat_capacity_level(vb->capacity);
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		/* crude Li-ion curve: 3.3 V empty .. 4.2 V full */
		val->intval = 3300000 + vb->capacity * 9000;
		break;
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		/* positive while charging, negative while discharging */
		val->intval = vb->online ? 500000 : -250000;
		break;
	case POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN:
		val->intval = 3000000;
		break;
	case POWER_SUPPLY_PROP_TEMP:
		val->intval = vb->temp;
		break;
	case POWER_SUPPLY_PROP_SCOPE:
		val->intval = POWER_SUPPLY_SCOPE_SYSTEM;
		break;
	case POWER_SUPPLY_PROP_MODEL_NAME:
		val->strval = "VBAT-3000";
		break;
	case POWER_SUPPLY_PROP_MANUFACTURER:
		val->strval = "Example";
		break;
	default:
		ret = -EINVAL;
	}
	mutex_unlock(&vb->lock);
	return ret;
}

/* set_property: simulation hooks (capacity, temperature). */
static int vbat_bat_set_property(struct power_supply *psy,
				 enum power_supply_property psp,
				 const union power_supply_propval *val)
{
	struct vbat *vb = power_supply_get_drvdata(psy);

	switch (psp) {
	case POWER_SUPPLY_PROP_CAPACITY:
		if (val->intval < 0 || val->intval > 100)
			return -EINVAL;
		mutex_lock(&vb->lock);
		vb->capacity = val->intval;
		mutex_unlock(&vb->lock);
		break;
	case POWER_SUPPLY_PROP_TEMP:
		mutex_lock(&vb->lock);
		vb->temp = val->intval;
		mutex_unlock(&vb->lock);
		break;
	default:
		return -EINVAL;
	}
	power_supply_changed(psy);
	return 0;
}

static int vbat_bat_property_is_writeable(struct power_supply *psy,
					  enum power_supply_property psp)
{
	return psp == POWER_SUPPLY_PROP_CAPACITY ||
	       psp == POWER_SUPPLY_PROP_TEMP;
}

/*
 * A supply listed in our supplied_from (here: vbat-ac names us in its
 * supplied_to) changed. A charger IC driver would re-read its status
 * registers; we just re-announce our (derived) status.
 */
static void vbat_bat_external_power_changed(struct power_supply *psy)
{
	struct vbat *vb = power_supply_get_drvdata(psy);

	dev_info(vb->dev, "external power changed: adapter %s\n",
		 vb->online ? "plugged" : "unplugged");
	power_supply_changed(psy);
}

static const struct power_supply_desc vbat_bat_desc = {
	.name			= "vbat",
	.type			= POWER_SUPPLY_TYPE_BATTERY,
	.properties		= vbat_bat_props,
	.num_properties		= ARRAY_SIZE(vbat_bat_props),
	.get_property		= vbat_bat_get_property,
	.set_property		= vbat_bat_set_property,
	.property_is_writeable	= vbat_bat_property_is_writeable,
	.external_power_changed	= vbat_bat_external_power_changed,
	/* TEMP would also create a thermal zone; 58-power has its own. */
	.no_thermal		= true,
};

/* ------------------------------------------------------------------ */
/* Simulation work                                                     */
/* ------------------------------------------------------------------ */

static void vbat_poll(struct work_struct *work)
{
	struct vbat *vb = container_of(to_delayed_work(work), struct vbat, poll);
	unsigned int period = READ_ONCE(tick_ms);
	bool changed = false;

	mutex_lock(&vb->lock);
	if (vb->online && vb->capacity < 100) {
		vb->capacity++;
		changed = true;
	} else if (!vb->online && vb->capacity > 0) {
		vb->capacity--;
		changed = true;
	}
	mutex_unlock(&vb->lock);

	if (changed)
		power_supply_changed(vb->bat);
	if (period)
		schedule_delayed_work(&vb->poll, msecs_to_jiffies(period));
}

static int vbat_probe(struct platform_device *pdev)
{
	struct power_supply_config cfg = { };
	struct device *dev = &pdev->dev;
	struct vbat *vb;
	int ret;

	vb = devm_kzalloc(dev, sizeof(*vb), GFP_KERNEL);
	if (!vb)
		return -ENOMEM;
	vb->dev = dev;
	vb->capacity = 80;
	vb->temp = 250;
	vb->online = true;
	ret = devm_mutex_init(dev, &vb->lock);
	if (ret)
		return ret;

	/* The battery first: the adapter's supplied_to refers to it by name. */
	cfg.drv_data = vb;
	cfg.fwnode = dev_fwnode(dev);	/* monitored-battery & co. on DT */
	vb->bat = devm_power_supply_register(dev, &vbat_bat_desc, &cfg);
	if (IS_ERR(vb->bat))
		return dev_err_probe(dev, PTR_ERR(vb->bat),
				     "cannot register battery\n");

	cfg.supplied_to = vbat_ac_supplied_to;
	cfg.num_supplicants = ARRAY_SIZE(vbat_ac_supplied_to);
	vb->ac = devm_power_supply_register(dev, &vbat_ac_desc, &cfg);
	if (IS_ERR(vb->ac))
		return dev_err_probe(dev, PTR_ERR(vb->ac),
				     "cannot register adapter\n");

	/* Cancelled automatically (cancel_delayed_work_sync) on unbind. */
	ret = devm_delayed_work_autocancel(dev, &vb->poll, vbat_poll);
	if (ret)
		return ret;
	if (tick_ms)
		schedule_delayed_work(&vb->poll, msecs_to_jiffies(tick_ms));

	platform_set_drvdata(pdev, vb);
	dev_info(dev, "battery %s and adapter %s registered\n",
		 vbat_bat_desc.name, vbat_ac_desc.name);
	return 0;
}

static const struct of_device_id vbat_of_match[] = {
	{ .compatible = "example,vbat" },
	{ }
};
MODULE_DEVICE_TABLE(of, vbat_of_match);

static const struct platform_device_id vbat_ids[] = {
	{ .name = "vbat" },
	{ }
};
MODULE_DEVICE_TABLE(platform, vbat_ids);

static struct platform_driver vbat_driver = {
	.probe		= vbat_probe,
	.id_table	= vbat_ids,
	.driver		= {
		.name		= "vbat",
		.of_match_table	= vbat_of_match,
	},
};
module_platform_driver(vbat_driver);

MODULE_DESCRIPTION("SDK template: power_supply battery and adapter");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
