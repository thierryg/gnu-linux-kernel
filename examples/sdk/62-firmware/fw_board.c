// SPDX-License-Identifier: GPL-2.0
/*
 * fw_board.c - board code for 62-firmware: creates the "vfw" device and a
 * "vprop" device described by a software node, i.e. the equivalent of
 *
 *	sensor {
 *		compatible = "example,vprop";
 *		label = "board-sensor";
 *		sample-rate-hz = <50>;
 *		channels = <0 1>;
 *		low-power;
 *	};
 *
 * Software nodes are what x86 platform code, MFD drivers and tests use
 * to give firmware properties to devices that have no DT/ACPI node.
 */
#include <linux/err.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/property.h>

static const u32 vprop_channels[] = { 0, 1 };

static const struct property_entry vprop_props[] = {
	PROPERTY_ENTRY_STRING("label", "board-sensor"),
	PROPERTY_ENTRY_U32("sample-rate-hz", 50),
	PROPERTY_ENTRY_U32_ARRAY("channels", vprop_channels),
	PROPERTY_ENTRY_BOOL("low-power"),
	{ }
};

static const struct software_node vprop_node = {
	.name = "board-sensor",
	.properties = vprop_props,
};

static struct platform_device *vfw_pdev, *vprop_pdev;

static int __init fw_board_init(void)
{
	struct platform_device_info info = {
		.name = "vprop",
		.id = 0,
		.swnode = &vprop_node,	/* registered with the device */
	};

	vfw_pdev = platform_device_register_simple("vfw", PLATFORM_DEVID_NONE,
						   NULL, 0);
	if (IS_ERR(vfw_pdev))
		return PTR_ERR(vfw_pdev);

	vprop_pdev = platform_device_register_full(&info);
	if (IS_ERR(vprop_pdev)) {
		platform_device_unregister(vfw_pdev);
		return PTR_ERR(vprop_pdev);
	}
	return 0;
}

static void __exit fw_board_exit(void)
{
	platform_device_unregister(vprop_pdev);
	platform_device_unregister(vfw_pdev);
}

module_init(fw_board_init);
module_exit(fw_board_exit);

MODULE_DESCRIPTION("SDK: board code for the 62-firmware templates");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
