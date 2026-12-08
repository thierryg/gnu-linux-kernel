// SPDX-License-Identifier: GPL-2.0
/*
 * sdki2c.c - SDK template: an I2C client driver with regmap and hwmon.
 *
 * The chip is a (fictional) temperature sensor at address 0x48 with 8-bit
 * registers, reached by SMBus "byte data" transfers:
 *
 *   0x00 TEMP_MSB  ro  temperature, signed, integer degrees C
 *   0x01 TEMP_LSB  ro  fraction, 1/256 degree
 *   0x02 CONFIG    rw  bit 0 SHUTDOWN (low-power mode)
 *   0x03 TMAX      rw  alarm threshold, integer degrees C
 *   0x0f WHO_AM_I  ro  0x5a
 *
 * In the lab the chip is emulated by i2c-stub (an SMBus adapter that answers
 * at chosen addresses with a 256-byte register file that i2cset can fill).
 * With real silicon, nothing in this file changes.
 *
 * What the template shows:
 *   - i2c_driver with I2C ID, OF and ACPI tables (instantiation from DT,
 *     ACPI, board code, or user space through new_device);
 *   - probe(client) (single-argument since 6.3), adapter functionality check,
 *     chip identification before anything else;
 *   - regmap over I2C (regmap picks I2C or SMBus transfers depending on the
 *     adapter's functionality), a register cache, its debugfs view;
 *   - a hwmon device (the right ABI for a sensor: temp1_input, temp1_max)
 *     instead of private sysfs files;
 *   - runtime PM: the chip is put in SHUTDOWN after 1 s of inactivity and
 *     woken up for a measurement; regcache restores CONFIG/TMAX at resume.
 */
#include <linux/bits.h>
#include <linux/hwmon.h>
#include <linux/i2c.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/pm_runtime.h>
#include <linux/regmap.h>

#define SDKI2C_TEMP_MSB		0x00
#define SDKI2C_TEMP_LSB		0x01
#define SDKI2C_CONFIG		0x02
#define  SDKI2C_CONFIG_SHUTDOWN	BIT(0)
#define SDKI2C_TMAX		0x03
#define SDKI2C_WHO_AM_I		0x0f
#define SDKI2C_ID		0x5a

struct sdki2c {
	struct device *dev;
	struct regmap *map;	/* regmap has its own lock: no driver lock needed */
};

static bool sdki2c_volatile(struct device *dev, unsigned int reg)
{
	return reg == SDKI2C_TEMP_MSB || reg == SDKI2C_TEMP_LSB;
}

static bool sdki2c_writeable(struct device *dev, unsigned int reg)
{
	return reg == SDKI2C_CONFIG || reg == SDKI2C_TMAX;
}

static const struct regmap_config sdki2c_regmap = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = SDKI2C_WHO_AM_I,
	.volatile_reg = sdki2c_volatile,
	.writeable_reg = sdki2c_writeable,
	.cache_type = REGCACHE_MAPLE,
};

/* hwmon: which attributes exist and with which permissions. */
static umode_t sdki2c_is_visible(const void *data, enum hwmon_sensor_types type,
				 u32 attr, int channel)
{
	if (type != hwmon_temp)
		return 0;
	switch (attr) {
	case hwmon_temp_input:
		return 0444;
	case hwmon_temp_max:
		return 0644;
	default:
		return 0;
	}
}

/* hwmon read: process context (a sysfs read), may sleep: I2C transfers ok. */
static int sdki2c_read(struct device *dev, enum hwmon_sensor_types type,
		       u32 attr, int channel, long *val)
{
	struct sdki2c *s = dev_get_drvdata(dev);
	u8 raw[2];
	unsigned int v;
	int ret;

	ret = pm_runtime_resume_and_get(s->dev);
	if (ret)
		return ret;
	switch (attr) {
	case hwmon_temp_input:
		/* MSB then LSB: a real chip latches the LSB when MSB is read. */
		ret = regmap_bulk_read(s->map, SDKI2C_TEMP_MSB, raw, 2);
		if (!ret)	/* hwmon unit: millidegree Celsius */
			*val = ((s8)raw[0] * 256 + raw[1]) * 1000 / 256;
		break;
	case hwmon_temp_max:
		ret = regmap_read(s->map, SDKI2C_TMAX, &v);
		if (!ret)
			*val = (s8)v * 1000;
		break;
	default:
		ret = -EOPNOTSUPP;
	}
	pm_runtime_mark_last_busy(s->dev);
	pm_runtime_put_autosuspend(s->dev);
	return ret;
}

static int sdki2c_write(struct device *dev, enum hwmon_sensor_types type,
			u32 attr, int channel, long val)
{
	struct sdki2c *s = dev_get_drvdata(dev);

	if (attr != hwmon_temp_max)
		return -EOPNOTSUPP;
	val = clamp_val(val, -128000, 127000) / 1000;
	/* Cached register: written now, or at resume if suspended. */
	return regmap_write(s->map, SDKI2C_TMAX, (u8)val);
}

static const struct hwmon_ops sdki2c_hwmon_ops = {
	.is_visible = sdki2c_is_visible,
	.read = sdki2c_read,
	.write = sdki2c_write,
};

static const struct hwmon_channel_info * const sdki2c_info[] = {
	HWMON_CHANNEL_INFO(temp, HWMON_T_INPUT | HWMON_T_MAX),
	NULL
};

static const struct hwmon_chip_info sdki2c_chip = {
	.ops = &sdki2c_hwmon_ops,
	.info = sdki2c_info,
};

/*
 * probe(): process context, the I2C adapter is locked per transfer only.
 * The struct i2c_client gives the address and the adapter.
 */
static int sdki2c_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct device *hwmon;
	struct sdki2c *s;
	unsigned int id;
	int ret;

	/* What the adapter can do: i2c-stub is SMBus-only, no raw I2C. */
	if (!i2c_check_functionality(client->adapter, I2C_FUNC_SMBUS_BYTE_DATA))
		return dev_err_probe(dev, -EOPNOTSUPP, "adapter lacks SMBus byte data\n");

	s = devm_kzalloc(dev, sizeof(*s), GFP_KERNEL);
	if (!s)
		return -ENOMEM;
	s->dev = dev;
	s->map = devm_regmap_init_i2c(client, &sdki2c_regmap);
	if (IS_ERR(s->map))
		return dev_err_probe(dev, PTR_ERR(s->map), "regmap\n");

	ret = regmap_read(s->map, SDKI2C_WHO_AM_I, &id);
	if (ret)
		return dev_err_probe(dev, ret, "no answer at 0x%02x\n", client->addr);
	if (id != SDKI2C_ID)
		return dev_err_probe(dev, -ENODEV, "WHO_AM_I 0x%02x, expected 0x%02x\n",
				     id, SDKI2C_ID);
	i2c_set_clientdata(client, s);

	/* Device is powered (set_active); allow it to suspend after 1 s idle. */
	pm_runtime_set_autosuspend_delay(dev, 1000);
	pm_runtime_use_autosuspend(dev);
	ret = devm_pm_runtime_set_active_enabled(dev);
	if (ret)
		return ret;

	hwmon = devm_hwmon_device_register_with_info(dev, client->name, s,
						     &sdki2c_chip, NULL);
	if (IS_ERR(hwmon))
		return PTR_ERR(hwmon);
	pm_runtime_idle(dev);		/* start the autosuspend timer */
	dev_info(dev, "sensor at 0x%02x on %s, %s\n", client->addr,
		 client->adapter->name, dev_name(hwmon));
	return 0;
}

static int sdki2c_runtime_suspend(struct device *dev)
{
	struct sdki2c *s = dev_get_drvdata(dev);
	int ret;

	ret = regmap_set_bits(s->map, SDKI2C_CONFIG, SDKI2C_CONFIG_SHUTDOWN);
	if (ret)
		return ret;
	/* From here, writes go to the cache only; the chip may lose them. */
	regcache_cache_only(s->map, true);
	regcache_mark_dirty(s->map);
	return 0;
}

static int sdki2c_runtime_resume(struct device *dev)
{
	struct sdki2c *s = dev_get_drvdata(dev);
	int ret;

	regcache_cache_only(s->map, false);
	/* Clear SHUTDOWN in the cache, then write back every cached register. */
	regmap_clear_bits(s->map, SDKI2C_CONFIG, SDKI2C_CONFIG_SHUTDOWN);
	ret = regcache_sync(s->map);
	return ret;
}

static DEFINE_RUNTIME_DEV_PM_OPS(sdki2c_pm, sdki2c_runtime_suspend,
				 sdki2c_runtime_resume, NULL);

/* echo sdki2c 0x48 > /sys/bus/i2c/devices/i2c-N/new_device matches this. */
static const struct i2c_device_id sdki2c_id[] = {
	{ "sdki2c" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, sdki2c_id);

static const struct of_device_id sdki2c_of_match[] = {
	{ .compatible = "example,sdki2c" },
	{ }
};
MODULE_DEVICE_TABLE(of, sdki2c_of_match);

static const struct acpi_device_id sdki2c_acpi_match[] = {
	{ "XMPL0002" },
	{ }
};
MODULE_DEVICE_TABLE(acpi, sdki2c_acpi_match);

static struct i2c_driver sdki2c_driver = {
	.driver = {
		.name = "sdki2c",
		.of_match_table = sdki2c_of_match,
		.acpi_match_table = sdki2c_acpi_match,
		.pm = pm_ptr(&sdki2c_pm),
	},
	.probe = sdki2c_probe,
	.id_table = sdki2c_id,
};
module_i2c_driver(sdki2c_driver);

MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("SDK template: I2C temperature sensor with regmap and hwmon");
MODULE_LICENSE("GPL");
