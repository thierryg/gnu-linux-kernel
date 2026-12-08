// SPDX-License-Identifier: GPL-2.0
/*
 * vled_board.c - "board file" for 56-led: software nodes equivalent to
 *
 *	led-controller {
 *		compatible = "example,vled";
 *		led@0 { reg = <0>; color = <LED_COLOR_ID_RED>;
 *			function = LED_FUNCTION_STATUS; };
 *		led@1 { reg = <1>; color = <LED_COLOR_ID_GREEN>;
 *			function = LED_FUNCTION_ACTIVITY;
 *			linux,default-trigger = "sdk-pulse"; };
 *		led@2 { reg = <2>; color = <LED_COLOR_ID_BLUE>;
 *			function = LED_FUNCTION_INDICATOR; max-brightness = <15>; };
 *	};
 *	backlight { compatible = "example,vbacklight";
 *		    max-brightness = <1023>; default-brightness = <512>; };
 */
#include <dt-bindings/leds/common.h>
#include <linux/err.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/property.h>

static const struct software_node vled_node = { .name = "vled" };

static const struct property_entry led0_props[] = {
	PROPERTY_ENTRY_U32("reg", 0),
	PROPERTY_ENTRY_U32("color", LED_COLOR_ID_RED),
	PROPERTY_ENTRY_STRING("function", LED_FUNCTION_STATUS),
	{ }
};

static const struct property_entry led1_props[] = {
	PROPERTY_ENTRY_U32("reg", 1),
	PROPERTY_ENTRY_U32("color", LED_COLOR_ID_GREEN),
	PROPERTY_ENTRY_STRING("function", LED_FUNCTION_ACTIVITY),
	PROPERTY_ENTRY_STRING("linux,default-trigger", "sdk-pulse"),
	{ }
};

static const struct property_entry led2_props[] = {
	PROPERTY_ENTRY_U32("reg", 2),
	PROPERTY_ENTRY_U32("color", LED_COLOR_ID_BLUE),
	PROPERTY_ENTRY_STRING("function", LED_FUNCTION_INDICATOR),
	PROPERTY_ENTRY_U32("max-brightness", 15),
	{ }
};

static const struct software_node led_nodes[] = {
	{ .name = "led@0", .parent = &vled_node, .properties = led0_props },
	{ .name = "led@1", .parent = &vled_node, .properties = led1_props },
	{ .name = "led@2", .parent = &vled_node, .properties = led2_props },
};

static const struct property_entry bl_props[] = {
	PROPERTY_ENTRY_U32("max-brightness", 1023),
	PROPERTY_ENTRY_U32("default-brightness", 512),
	{ }
};

static const struct software_node bl_node = {
	.name = "vbacklight", .properties = bl_props,
};

/* Parents before children: registration order matters. */
static const struct software_node *const nodes[] = {
	&vled_node, &led_nodes[0], &led_nodes[1], &led_nodes[2], &bl_node, NULL
};

static struct platform_device *led_pdev, *bl_pdev;

static struct platform_device *add_pdev(const char *name,
					const struct software_node *node)
{
	struct platform_device_info info = {
		.name = name,
		.id = PLATFORM_DEVID_NONE,
		.fwnode = software_node_fwnode(node),
	};

	return platform_device_register_full(&info);
}

static int __init vled_board_init(void)
{
	int ret;

	ret = software_node_register_node_group(nodes);
	if (ret)
		return ret;
	led_pdev = add_pdev("vled", &vled_node);
	if (IS_ERR(led_pdev)) {
		ret = PTR_ERR(led_pdev);
		goto err_nodes;
	}
	bl_pdev = add_pdev("vbacklight", &bl_node);
	if (IS_ERR(bl_pdev)) {
		ret = PTR_ERR(bl_pdev);
		goto err_led;
	}
	return 0;

err_led:
	platform_device_unregister(led_pdev);
err_nodes:
	software_node_unregister_node_group(nodes);
	return ret;
}

static void __exit vled_board_exit(void)
{
	platform_device_unregister(bl_pdev);
	platform_device_unregister(led_pdev);
	software_node_unregister_node_group(nodes);
}

module_init(vled_board_init);
module_exit(vled_board_exit);

MODULE_DESCRIPTION("SDK: board code creating vled/vbacklight with software nodes");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
