// SPDX-License-Identifier: GPL-2.0
/*
 * power_board.c - board code instantiating the 58-power devices, the
 * no-DT equivalent of:
 *
 *	pmic {
 *		compatible = "example,vreg";
 *		regulators {
 *			ldo1: ldo1 {
 *				regulator-name = "vreg-ldo1";
 *				regulator-min-microvolt = <1000000>;
 *				regulator-max-microvolt = <3300000>;
 *			};
 *		};
 *	};
 *	sensor { compatible = "example,vreg-consumer"; vdd-supply = <&ldo1>; };
 *	battery { compatible = "example,vbat"; };
 *	sensor-thermal { compatible = "example,vthermal"; };
 *
 * The regulator constraints are passed as platform data
 * (struct regulator_init_data), the historical board-file way that the
 * regulator core still supports alongside DT and ACPI.
 */
#include <linux/err.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/regulator/machine.h>

/* "vdd" of device "vreg-consumer" is supplied by this regulator. */
static struct regulator_consumer_supply vreg_ldo1_consumers[] = {
	REGULATOR_SUPPLY("vdd", "vreg-consumer"),
};

static struct regulator_init_data vreg_ldo1_init = {
	.constraints = {
		.name		= "vreg-ldo1",
		.min_uV		= 1000000,
		.max_uV		= 3300000,
		/* what consumers may do; anything else is refused */
		.valid_ops_mask	= REGULATOR_CHANGE_VOLTAGE |
				  REGULATOR_CHANGE_STATUS,
	},
	.num_consumer_supplies	= ARRAY_SIZE(vreg_ldo1_consumers),
	.consumer_supplies	= vreg_ldo1_consumers,
};

static const struct platform_device_info power_devs[] = {
	{
		.name = "vreg", .id = PLATFORM_DEVID_NONE,
		.data = &vreg_ldo1_init, .size_data = sizeof(vreg_ldo1_init),
	},
	{ .name = "vreg-consumer", .id = PLATFORM_DEVID_NONE },
	{ .name = "vbat", .id = PLATFORM_DEVID_NONE },
	{ .name = "vthermal", .id = PLATFORM_DEVID_NONE },
};

static struct platform_device *pdevs[ARRAY_SIZE(power_devs)];

static void power_board_unregister(int n)
{
	/* reverse order: consumers before providers */
	while (--n >= 0)
		platform_device_unregister(pdevs[n]);
}

static int __init power_board_init(void)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(power_devs); i++) {
		pdevs[i] = platform_device_register_full(&power_devs[i]);
		if (IS_ERR(pdevs[i])) {
			int ret = PTR_ERR(pdevs[i]);

			power_board_unregister(i);
			return ret;
		}
	}
	return 0;
}

static void __exit power_board_exit(void)
{
	power_board_unregister(ARRAY_SIZE(power_devs));
}

module_init(power_board_init);
module_exit(power_board_exit);

MODULE_DESCRIPTION("SDK: board code for the 58-power templates");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
