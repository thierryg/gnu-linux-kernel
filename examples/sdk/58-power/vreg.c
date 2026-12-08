// SPDX-License-Identifier: GPL-2.0
/*
 * vreg.c - SDK template: a voltage regulator (LDO) provider.
 *
 * The "PMIC" is a two-register file reached through a regmap whose bus
 * is two callbacks (reg_read/reg_write): replace them by an I2C/SPI regmap
 * (devm_regmap_init_i2c) and the rest of the driver is unchanged.
 *
 *   VREG_CTRL  (0x00)  bit 0: output enable
 *   VREG_VSEL  (0x01)  bits 5..0: voltage selector
 *
 * Selector -> voltage is described by two linear ranges:
 *   sel  0..31: 0.80 V + sel * 50 mV  (0.80 .. 2.35 V)
 *   sel 32..41: 2.40 V + (sel - 32) * 100 mV  (2.40 .. 3.30 V)
 *
 * Because the register layout is declared in regulator_desc (enable_reg,
 * vsel_reg, ...), every operation is a generic regmap helper from the
 * regulator core: the driver writes almost no code. Constraints (allowed
 * range, which operations user consumers may perform, consumer names)
 * come from the board: platform data here, a DT node with
 * regulator-min-microvolt & co. on a DT system (desc.of_match).
 *
 * debugfs: /sys/kernel/debug/vreg/fault  ("oc" raises an over-current
 * event, as a PMIC interrupt handler would).
 */
#include <linux/debugfs.h>
#include <linux/err.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/regulator/driver.h>
#include <linux/regulator/machine.h>
#include <linux/string.h>
#include <linux/uaccess.h>

#define VREG_CTRL		0x00
#define VREG_CTRL_EN		BIT(0)
#define VREG_VSEL		0x01
#define VREG_VSEL_MASK		GENMASK(5, 0)
#define VREG_NUM_REGS		2

struct vreg {
	struct device *dev;
	struct regmap *regmap;
	struct regulator_dev *rdev;
	u8 hw[VREG_NUM_REGS];	/* the simulated register file */
	struct dentry *dbg;
};

/* ------------------------------------------------------------------ */
/* regmap "bus": the register access layer                             */
/* ------------------------------------------------------------------ */

/*
 * regmap serializes calls with its own lock (a mutex by default), so the
 * two callbacks need no locking of their own.
 */
static int vreg_reg_read(void *context, unsigned int reg, unsigned int *val)
{
	struct vreg *vr = context;

	*val = vr->hw[reg];
	return 0;
}

static int vreg_reg_write(void *context, unsigned int reg, unsigned int val)
{
	struct vreg *vr = context;

	vr->hw[reg] = val;
	return 0;
}

static const struct regmap_config vreg_regmap_config = {
	.name		= "vreg",
	.reg_bits	= 8,
	.val_bits	= 8,
	.max_register	= VREG_NUM_REGS - 1,
	.reg_read	= vreg_reg_read,
	.reg_write	= vreg_reg_write,
	/* Real PMIC on a slow bus: REGCACHE_MAPLE avoids re-reading. */
	.cache_type	= REGCACHE_NONE,
};

/* ------------------------------------------------------------------ */
/* regulator description                                               */
/* ------------------------------------------------------------------ */

static const struct linear_range vreg_ranges[] = {
	REGULATOR_LINEAR_RANGE(800000, 0, 31, 50000),
	REGULATOR_LINEAR_RANGE(2400000, 32, 41, 100000),
};

/*
 * All callbacks are core helpers driven by the register fields of the
 * descriptor. A driver only writes its own when the hardware is unusual
 * (e.g. a voltage needing two registers, a status register to decode).
 */
static const struct regulator_ops vreg_ops = {
	.enable			= regulator_enable_regmap,
	.disable		= regulator_disable_regmap,
	.is_enabled		= regulator_is_enabled_regmap,
	.list_voltage		= regulator_list_voltage_linear_range,
	.map_voltage		= regulator_map_voltage_linear_range,
	.get_voltage_sel	= regulator_get_voltage_sel_regmap,
	.set_voltage_sel	= regulator_set_voltage_sel_regmap,
	.set_voltage_time_sel	= regulator_set_voltage_time_sel,
};

static const struct regulator_desc vreg_desc = {
	.name		= "vreg-ldo1",
	.of_match	= "ldo1",		/* child of "regulators" in DT */
	.regulators_node = "regulators",
	.id		= 0,
	.type		= REGULATOR_VOLTAGE,
	.owner		= THIS_MODULE,
	.ops		= &vreg_ops,
	.n_voltages	= 42,
	.linear_ranges	= vreg_ranges,
	.n_linear_ranges = ARRAY_SIZE(vreg_ranges),
	.vsel_reg	= VREG_VSEL,
	.vsel_mask	= VREG_VSEL_MASK,
	.enable_reg	= VREG_CTRL,
	.enable_mask	= VREG_CTRL_EN,
	.enable_time	= 200,			/* us, output settling */
	.ramp_delay	= 10000,		/* uV/us slew rate */
};

/* ------------------------------------------------------------------ */
/* debugfs fault injection                                             */
/* ------------------------------------------------------------------ */

/*
 * A PMIC signals over-current/under-voltage by an interrupt; its threaded
 * handler forwards the event to every consumer's notifier. The core helper
 * regulator_notifier_call_chain() must be called from process context.
 */
static ssize_t vreg_fault_write(struct file *file, const char __user *ubuf,
				size_t len, loff_t *ppos)
{
	struct vreg *vr = file->private_data;
	char buf[8];

	if (len >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, len))
		return -EFAULT;
	buf[len] = '\0';

	if (sysfs_streq(buf, "oc")) {
		dev_warn(vr->dev, "over-current detected\n");
		regulator_notifier_call_chain(vr->rdev,
					      REGULATOR_EVENT_OVER_CURRENT,
					      NULL);
		return len;
	}
	return -EINVAL;
}

static const struct file_operations vreg_fault_fops = {
	.owner	= THIS_MODULE,
	.open	= simple_open,
	.write	= vreg_fault_write,
};

static void vreg_debugfs_remove(void *data)
{
	debugfs_remove_recursive(data);
}

/* ------------------------------------------------------------------ */
/* probe                                                               */
/* ------------------------------------------------------------------ */

static int vreg_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct regulator_config cfg = { };
	struct vreg *vr;
	int ret;

	vr = devm_kzalloc(dev, sizeof(*vr), GFP_KERNEL);
	if (!vr)
		return -ENOMEM;
	vr->dev = dev;
	vr->hw[VREG_VSEL] = 10;		/* reset value: 1.30 V, disabled */

	/* NULL bus + reg_read/reg_write in the config: a "custom" regmap. */
	vr->regmap = devm_regmap_init(dev, NULL, vr, &vreg_regmap_config);
	if (IS_ERR(vr->regmap))
		return dev_err_probe(dev, PTR_ERR(vr->regmap),
				     "cannot create regmap\n");

	cfg.dev = dev;
	cfg.driver_data = vr;
	cfg.regmap = vr->regmap;
	/*
	 * Board constraints. With DT, leave init_data NULL: the core parses
	 * the node matched by desc.of_match under desc.regulators_node.
	 */
	cfg.init_data = dev_get_platdata(dev);

	vr->rdev = devm_regulator_register(dev, &vreg_desc, &cfg);
	if (IS_ERR(vr->rdev))
		return dev_err_probe(dev, PTR_ERR(vr->rdev),
				     "cannot register regulator\n");

	vr->dbg = debugfs_create_dir("vreg", NULL);
	debugfs_create_file("fault", 0200, vr->dbg, vr, &vreg_fault_fops);
	ret = devm_add_action_or_reset(dev, vreg_debugfs_remove, vr->dbg);
	if (ret)
		return ret;

	platform_set_drvdata(pdev, vr);
	dev_info(dev, "%s registered, %u voltages\n", vreg_desc.name,
		 vreg_desc.n_voltages);
	return 0;
}

static const struct of_device_id vreg_of_match[] = {
	{ .compatible = "example,vreg" },
	{ }
};
MODULE_DEVICE_TABLE(of, vreg_of_match);

static const struct platform_device_id vreg_ids[] = {
	{ .name = "vreg" },
	{ }
};
MODULE_DEVICE_TABLE(platform, vreg_ids);

static struct platform_driver vreg_driver = {
	.probe		= vreg_probe,
	.id_table	= vreg_ids,
	.driver		= {
		.name		= "vreg",
		.of_match_table	= vreg_of_match,
	},
};
module_platform_driver(vreg_driver);

MODULE_DESCRIPTION("SDK template: regmap-based LDO regulator");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
