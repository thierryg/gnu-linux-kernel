// SPDX-License-Identifier: GPL-2.0
/*
 * vmfd_board.c - instantiates the vmfd chip. On real hardware the core is
 * an I2C/SPI device described in DT:
 *
 *	pmic@34 {
 *		compatible = "example,vmfd";
 *		reg = <0x34>;
 *		interrupt-parent = <&gpio1>;
 *		interrupts = <5 IRQ_TYPE_LEVEL_LOW>;
 *		interrupt-controller;
 *		#interrupt-cells = <1>;
 *		gpio-controller;
 *		#gpio-cells = <2>;
 *	};
 *
 * and the cells need no node of their own (or get one through
 * mfd_cell.of_compatible when they have properties).
 */
#include <linux/err.h>
#include <linux/module.h>
#include <linux/platform_device.h>

static struct platform_device *pdev;

static int __init vmfd_board_init(void)
{
	pdev = platform_device_register_simple("vmfd", PLATFORM_DEVID_NONE,
					       NULL, 0);
	return PTR_ERR_OR_ZERO(pdev);
}

static void __exit vmfd_board_exit(void)
{
	platform_device_unregister(pdev);
}

module_init(vmfd_board_init);
module_exit(vmfd_board_exit);

MODULE_DESCRIPTION("SDK: board code creating the vmfd chip");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
