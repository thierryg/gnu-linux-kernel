// SPDX-License-Identifier: GPL-2.0
/*
 * kdt_sensor_dev.c - "board code": declares two kdt-sensor platform devices,
 * the job a Device Tree or ACPI table does on real hardware. Properties are
 * attached as a software node, so the driver reads them with the same
 * device_property_*() calls it would use on DT or ACPI.
 */
#include <linux/err.h>
#include <linux/ioport.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/property.h>

static const struct property_entry kdt_props0[] = {
	PROPERTY_ENTRY_STRING("label", "boiler"),
	PROPERTY_ENTRY_U32("kdt,period-ms", 250),
	{ }
};

static const struct property_entry kdt_props1[] = {
	PROPERTY_ENTRY_STRING("label", "garage"),
	{ }			/* period-ms absent: driver default */
};

static const struct resource kdt_res0[] = {
	DEFINE_RES_MEM_NAMED(0x7f000000, 0x100, "kdt-regs"),
};

static struct platform_device *pdevs[2];

static int __init kdt_board_init(void)
{
	struct platform_device_info info[2] = {
		{ .name = "kdt-sensor", .id = 0, .res = kdt_res0,
		  .num_res = ARRAY_SIZE(kdt_res0), .properties = kdt_props0 },
		{ .name = "kdt-sensor", .id = 1, .properties = kdt_props1 },
	};
	int i;

	for (i = 0; i < ARRAY_SIZE(info); i++) {
		pdevs[i] = platform_device_register_full(&info[i]);
		if (IS_ERR(pdevs[i])) {
			int ret = PTR_ERR(pdevs[i]);

			while (--i >= 0)
				platform_device_unregister(pdevs[i]);
			return ret;
		}
	}
	return 0;
}

static void __exit kdt_board_exit(void)
{
	int i;

	for (i = ARRAY_SIZE(pdevs) - 1; i >= 0; i--)
		platform_device_unregister(pdevs[i]);
}

module_init(kdt_board_init);
module_exit(kdt_board_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("Registers two kdt-sensor platform devices");
