// SPDX-License-Identifier: GPL-2.0
/*
 * vgpio_board.c - "board file" instantiating the vgpio controller and its
 * consumer with software nodes, the x86/no-DT equivalent of:
 *
 *	gpio0: gpio-controller {
 *		compatible = "example,vgpio";
 *		gpio-controller;
 *		#gpio-cells = <2>;
 *		interrupt-controller;
 *		#interrupt-cells = <2>;
 *		ngpios = <8>;
 *	};
 *	button-led {
 *		compatible = "example,vgpio-consumer";
 *		button-gpios = <&gpio0 0 GPIO_ACTIVE_HIGH>;
 *		led-gpios = <&gpio0 4 GPIO_ACTIVE_HIGH>;
 *	};
 *
 * Software nodes (since 5.0; GPIO lookups through them since 6.2) replace
 * the older gpiod_lookup_table, which matched chips by label string.
 */
#include <linux/err.h>
#include <linux/gpio/machine.h>
#include <linux/gpio/property.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/property.h>

static const struct property_entry vgpio_chip_props[] = {
	PROPERTY_ENTRY_U32("ngpios", 8),
	{ }
};

static const struct software_node vgpio_chip_node = {
	.name = "vgpio",
	.properties = vgpio_chip_props,
};

static const struct property_entry vgpio_consumer_props[] = {
	PROPERTY_ENTRY_GPIO("button-gpios", &vgpio_chip_node, 0,
			    GPIO_ACTIVE_HIGH),
	PROPERTY_ENTRY_GPIO("led-gpios", &vgpio_chip_node, 4, GPIO_ACTIVE_HIGH),
	{ }
};

static const struct software_node vgpio_consumer_node = {
	.name = "vgpio-consumer",
	.properties = vgpio_consumer_props,
};

static const struct software_node *const vgpio_nodes[] = {
	&vgpio_chip_node, &vgpio_consumer_node, NULL
};

static struct platform_device *chip_pdev, *consumer_pdev;

static int __init vgpio_board_init(void)
{
	struct platform_device_info info = {
		.id = PLATFORM_DEVID_NONE,
	};
	int ret;

	/* Register the nodes first: references between them must resolve. */
	ret = software_node_register_node_group(vgpio_nodes);
	if (ret)
		return ret;

	info.name = "vgpio";
	info.fwnode = software_node_fwnode(&vgpio_chip_node);
	chip_pdev = platform_device_register_full(&info);
	if (IS_ERR(chip_pdev)) {
		ret = PTR_ERR(chip_pdev);
		goto err_nodes;
	}

	info.name = "vgpio-consumer";
	info.fwnode = software_node_fwnode(&vgpio_consumer_node);
	consumer_pdev = platform_device_register_full(&info);
	if (IS_ERR(consumer_pdev)) {
		ret = PTR_ERR(consumer_pdev);
		goto err_chip;
	}
	return 0;

err_chip:
	platform_device_unregister(chip_pdev);
err_nodes:
	software_node_unregister_node_group(vgpio_nodes);
	return ret;
}

static void __exit vgpio_board_exit(void)
{
	/* Consumer first: it holds GPIOs and an IRQ of the controller. */
	platform_device_unregister(consumer_pdev);
	platform_device_unregister(chip_pdev);
	software_node_unregister_node_group(vgpio_nodes);
}

module_init(vgpio_board_init);
module_exit(vgpio_board_exit);

MODULE_DESCRIPTION("SDK: board code creating vgpio devices with software nodes");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
