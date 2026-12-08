// SPDX-License-Identifier: GPL-2.0
/*
 * vthermal.c - SDK template: a temperature sensor registered as a thermal
 * zone, and a fan registered as a cooling device bound to it.
 *
 *   thermal zone "vthermal"  trips: passive 50 C (writable), hot 80 C,
 *                            critical 100 C; governor step_wise
 *   cooling device "vfan"    states 0..3 (off, low, medium, high)
 *
 * When the temperature crosses the passive trip, the step_wise governor
 * raises the fan state one step per evaluation (every passive_delay ms)
 * until the temperature falls below trip - hysteresis, then lowers it.
 *
 * sysfs ABI:
 *   platform device:  sim_temp (RW, millidegree C) - the simulated sensor
 *   /sys/class/thermal/thermal_zoneN/{type,temp,mode,policy,trip_point_*}
 *   /sys/class/thermal/thermal_zoneN/emul_temp (CONFIG_THERMAL_EMULATION)
 *   /sys/class/thermal/cooling_deviceM/{type,max_state,cur_state}
 *
 * On a DT system, use devm_thermal_of_zone_register(): trips, polling
 * delays and cooling maps then come from the thermal-zones node.
 */
#include <linux/err.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/string.h>
#include <linux/sysfs.h>
#include <linux/thermal.h>

#define VFAN_MAX_STATE	3

struct vthermal {
	struct device *dev;
	struct thermal_zone_device *tz;
	struct thermal_cooling_device *fan;
	struct mutex lock;		/* protects fan_state */
	int sim_temp;			/* millidegree Celsius */
	unsigned long fan_state;
};

/* ------------------------------------------------------------------ */
/* Thermal zone operations                                             */
/* ------------------------------------------------------------------ */

/* Read the sensor (a real driver reads an ADC/I2C register here). */
static int vthermal_get_temp(struct thermal_zone_device *tz, int *temp)
{
	struct vthermal *vt = thermal_zone_device_priv(tz);

	*temp = READ_ONCE(vt->sim_temp);
	return 0;
}

/*
 * Decide which cooling devices are bound to which trips (replaces the
 * old .bind/.unbind callbacks). The core calls it for every trip when a
 * zone or a cooling device is registered. Here: our fan, on the passive
 * trip, full range of states.
 */
static bool vthermal_should_bind(struct thermal_zone_device *tz,
				 const struct thermal_trip *trip,
				 struct thermal_cooling_device *cdev,
				 struct cooling_spec *c)
{
	if (trip->type != THERMAL_TRIP_PASSIVE || strcmp(cdev->type, "vfan"))
		return false;
	c->lower = 0;
	c->upper = VFAN_MAX_STATE;
	return true;
}

/* Hot trip crossed: warn (a platform could start throttling here). */
static void vthermal_hot(struct thermal_zone_device *tz)
{
	struct vthermal *vt = thermal_zone_device_priv(tz);

	dev_warn(vt->dev, "hot trip crossed (%d mC)\n", READ_ONCE(vt->sim_temp));
}

/*
 * Critical trip crossed. The default (NULL) is
 * thermal_zone_device_critical(): emergency orderly power-off. A real
 * driver keeps that default; this template only logs, so that the test
 * can cross the trip without shutting the VM down.
 */
static void vthermal_critical(struct thermal_zone_device *tz)
{
	struct vthermal *vt = thermal_zone_device_priv(tz);

	dev_crit(vt->dev, "critical trip crossed: a real board powers off\n");
}

static const struct thermal_zone_device_ops vthermal_ops = {
	.get_temp	= vthermal_get_temp,
	.should_bind	= vthermal_should_bind,
	.hot		= vthermal_hot,
	.critical	= vthermal_critical,
};

static const struct thermal_trip vthermal_trips[] = {
	{
		.type = THERMAL_TRIP_PASSIVE, .temperature = 50000,
		.hysteresis = 2000, .flags = THERMAL_TRIP_FLAG_RW_TEMP,
	},
	{ .type = THERMAL_TRIP_HOT, .temperature = 80000 },
	{ .type = THERMAL_TRIP_CRITICAL, .temperature = 100000 },
};

static const struct thermal_zone_params vthermal_params = {
	.governor_name	= "step_wise",
	.no_hwmon	= false,	/* also exposed as hwmon tempN_input */
};

/* ------------------------------------------------------------------ */
/* Cooling device operations                                           */
/* ------------------------------------------------------------------ */

static int vfan_get_max_state(struct thermal_cooling_device *cdev,
			      unsigned long *state)
{
	*state = VFAN_MAX_STATE;
	return 0;
}

static int vfan_get_cur_state(struct thermal_cooling_device *cdev,
			      unsigned long *state)
{
	struct vthermal *vt = cdev->devdata;

	mutex_lock(&vt->lock);
	*state = vt->fan_state;
	mutex_unlock(&vt->lock);
	return 0;
}

/* Called by the governor (or a write to cur_state): drive the PWM/fan. */
static int vfan_set_cur_state(struct thermal_cooling_device *cdev,
			      unsigned long state)
{
	struct vthermal *vt = cdev->devdata;

	if (state > VFAN_MAX_STATE)
		return -EINVAL;
	mutex_lock(&vt->lock);
	if (state != vt->fan_state)
		dev_info(vt->dev, "fan state %lu -> %lu\n", vt->fan_state, state);
	vt->fan_state = state;
	mutex_unlock(&vt->lock);
	return 0;
}

static const struct thermal_cooling_device_ops vfan_ops = {
	.get_max_state	= vfan_get_max_state,
	.get_cur_state	= vfan_get_cur_state,
	.set_cur_state	= vfan_set_cur_state,
};

/* ------------------------------------------------------------------ */
/* sysfs: simulated sensor                                             */
/* ------------------------------------------------------------------ */

static ssize_t sim_temp_show(struct device *dev, struct device_attribute *attr,
			     char *buf)
{
	struct vthermal *vt = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", READ_ONCE(vt->sim_temp));
}

/*
 * A new sample: an interrupt-capable sensor would do the same from its
 * threshold IRQ handler, so that the zone needs no polling at all.
 */
static ssize_t sim_temp_store(struct device *dev, struct device_attribute *attr,
			      const char *buf, size_t count)
{
	struct vthermal *vt = dev_get_drvdata(dev);
	int temp, ret;

	ret = kstrtoint(buf, 0, &temp);
	if (ret)
		return ret;
	WRITE_ONCE(vt->sim_temp, temp);
	thermal_zone_device_update(vt->tz, THERMAL_EVENT_TEMP_SAMPLE);
	return count;
}
static DEVICE_ATTR_RW(sim_temp);

static struct attribute *vthermal_attrs[] = {
	&dev_attr_sim_temp.attr,
	NULL
};
ATTRIBUTE_GROUPS(vthermal);

/* ------------------------------------------------------------------ */
/* probe                                                               */
/* ------------------------------------------------------------------ */

static void vthermal_zone_unregister(void *data)
{
	thermal_zone_device_unregister(data);
}

static int vthermal_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct vthermal *vt;
	int ret;

	vt = devm_kzalloc(dev, sizeof(*vt), GFP_KERNEL);
	if (!vt)
		return -ENOMEM;
	vt->dev = dev;
	vt->sim_temp = 25000;
	ret = devm_mutex_init(dev, &vt->lock);
	if (ret)
		return ret;
	platform_set_drvdata(pdev, vt);

	/* Cooling device first: binding then happens at zone registration. */
	vt->fan = devm_thermal_cooling_device_register(dev, "vfan", vt,
						       &vfan_ops);
	if (IS_ERR(vt->fan))
		return dev_err_probe(dev, PTR_ERR(vt->fan),
				     "cannot register cooling device\n");

	/*
	 * passive_delay 100 ms: polling period while a passive trip is
	 * active; polling_delay 0: no polling otherwise (sim_temp_store
	 * reports every new sample).
	 */
	vt->tz = thermal_zone_device_register_with_trips("vthermal",
							 vthermal_trips,
							 ARRAY_SIZE(vthermal_trips),
							 vt, &vthermal_ops,
							 &vthermal_params,
							 100, 0);
	if (IS_ERR(vt->tz))
		return dev_err_probe(dev, PTR_ERR(vt->tz),
				     "cannot register thermal zone\n");
	ret = devm_add_action_or_reset(dev, vthermal_zone_unregister, vt->tz);
	if (ret)
		return ret;

	/* Zones are created disabled: enabling starts temperature checks. */
	ret = thermal_zone_device_enable(vt->tz);
	if (ret)
		return dev_err_probe(dev, ret, "cannot enable zone\n");

	dev_info(dev, "thermal zone %d with %zu trips, fan bound\n",
		 thermal_zone_device_id(vt->tz), ARRAY_SIZE(vthermal_trips));
	return 0;
}

static const struct of_device_id vthermal_of_match[] = {
	{ .compatible = "example,vthermal" },
	{ }
};
MODULE_DEVICE_TABLE(of, vthermal_of_match);

static const struct platform_device_id vthermal_ids[] = {
	{ .name = "vthermal" },
	{ }
};
MODULE_DEVICE_TABLE(platform, vthermal_ids);

static struct platform_driver vthermal_driver = {
	.probe		= vthermal_probe,
	.id_table	= vthermal_ids,
	.driver		= {
		.name		= "vthermal",
		.of_match_table	= vthermal_of_match,
		.dev_groups	= vthermal_groups,
	},
};
module_platform_driver(vthermal_driver);

MODULE_DESCRIPTION("SDK template: thermal zone with a cooling device");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
