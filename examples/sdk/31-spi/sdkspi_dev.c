// SPDX-License-Identifier: GPL-2.0
/*
 * sdkspi_dev.c - SDK template: an SPI client (protocol) driver with regmap.
 *
 * The chip: 8-bit registers, read = address | 0x80, auto-increment,
 *   0x0f WHO_AM_I (0x6b)   0x10..0x13 a 32-bit "value" (little endian)
 *   0x20 CTRL (bit 0: enable)
 * regmap_spi builds the SPI messages (command byte with the read flag, then
 * data) and caches what can be cached; the driver only deals in registers.
 * Device tree:
 *	&spi1 {
 *		sensor@0 {
 *			compatible = "example,sdkspi-dev";
 *			reg = <0>;			// chip select
 *			spi-max-frequency = <10000000>;
 *		};
 *	};
 */
#include <linux/module.h>
#include <linux/regmap.h>
#include <linux/spi/spi.h>

#define SDKSPI_WHO_AM_I		0x0f
#define SDKSPI_VALUE		0x10
#define SDKSPI_CTRL		0x20

struct sdkspi_dev {
	struct regmap *map;
};

static bool sdkspi_dev_volatile(struct device *dev, unsigned int reg)
{
	return reg >= SDKSPI_VALUE && reg < SDKSPI_VALUE + 4;
}

static const struct regmap_config sdkspi_dev_regmap = {
	.reg_bits = 8,
	.val_bits = 8,
	.read_flag_mask = 0x80,		/* MSB of the command byte = read */
	.max_register = 0x7f,
	.volatile_reg = sdkspi_dev_volatile,
	.cache_type = REGCACHE_MAPLE,
};

static ssize_t who_am_i_show(struct device *dev, struct device_attribute *attr,
			     char *buf)
{
	struct sdkspi_dev *d = dev_get_drvdata(dev);
	unsigned int v;
	int ret = regmap_read(d->map, SDKSPI_WHO_AM_I, &v);

	return ret ? ret : sysfs_emit(buf, "0x%02x\n", v);
}
static DEVICE_ATTR_RO(who_am_i);

/* A multi-byte register: one SPI transaction thanks to auto-increment. */
static ssize_t value_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct sdkspi_dev *d = dev_get_drvdata(dev);
	__le32 v;
	int ret = regmap_bulk_read(d->map, SDKSPI_VALUE, &v, sizeof(v));

	return ret ? ret : sysfs_emit(buf, "%u\n", le32_to_cpu(v));
}

static ssize_t value_store(struct device *dev, struct device_attribute *attr,
			   const char *buf, size_t count)
{
	struct sdkspi_dev *d = dev_get_drvdata(dev);
	__le32 v;
	u32 x;
	int ret = kstrtou32(buf, 0, &x);

	if (ret)
		return ret;
	v = cpu_to_le32(x);
	ret = regmap_bulk_write(d->map, SDKSPI_VALUE, &v, sizeof(v));
	return ret ? ret : count;
}
static DEVICE_ATTR_RW(value);

static struct attribute *sdkspi_dev_attrs[] = {
	&dev_attr_who_am_i.attr,
	&dev_attr_value.attr,
	NULL
};
ATTRIBUTE_GROUPS(sdkspi_dev);

static int sdkspi_dev_probe(struct spi_device *spi)
{
	struct device *dev = &spi->dev;
	struct sdkspi_dev *d;
	unsigned int id;
	int ret;

	d = devm_kzalloc(dev, sizeof(*d), GFP_KERNEL);
	if (!d)
		return -ENOMEM;
	/* Mode/speed/word size come from DT or board info; adjust if needed. */
	spi->bits_per_word = 8;
	ret = spi_setup(spi);
	if (ret)
		return ret;
	d->map = devm_regmap_init_spi(spi, &sdkspi_dev_regmap);
	if (IS_ERR(d->map))
		return PTR_ERR(d->map);
	ret = regmap_read(d->map, SDKSPI_WHO_AM_I, &id);
	if (ret)
		return ret;
	if (id != 0x6b)
		return dev_err_probe(dev, -ENODEV, "WHO_AM_I 0x%02x\n", id);
	spi_set_drvdata(spi, d);
	ret = regmap_write(d->map, SDKSPI_CTRL, 1);
	if (ret)
		return ret;
	dev_info(dev, "chip on %s CS%d, mode %u, %u Hz\n",
		 dev_name(&spi->controller->dev), spi_get_chipselect(spi, 0),
		 (u32)(spi->mode & SPI_MODE_X_MASK), spi->max_speed_hz);
	return 0;
}

/*
 * "sdkspi_dev" matches the board info / spi_new_device() modalias. The SPI
 * core also wants an entry for the part of each OF compatible after the
 * comma ("sdkspi-dev"): a device from DT has the uevent MODALIAS
 * "spi:sdkspi-dev", and only this table puts that alias in the module, so
 * without it udev cannot autoload the driver (the core warns at register).
 */
static const struct spi_device_id sdkspi_dev_id[] = {
	{ "sdkspi_dev" },
	{ "sdkspi-dev" },
	{ }
};
MODULE_DEVICE_TABLE(spi, sdkspi_dev_id);

static const struct of_device_id sdkspi_dev_of_match[] = {
	{ .compatible = "example,sdkspi-dev" },
	{ }
};
MODULE_DEVICE_TABLE(of, sdkspi_dev_of_match);

static struct spi_driver sdkspi_dev_driver = {
	.driver = {
		.name = "sdkspi_dev",
		.of_match_table = sdkspi_dev_of_match,
		.dev_groups = sdkspi_dev_groups,
	},
	.probe = sdkspi_dev_probe,
	.id_table = sdkspi_dev_id,
};
module_spi_driver(sdkspi_dev_driver);

MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("SDK template: SPI client driver with regmap");
MODULE_LICENSE("GPL");
