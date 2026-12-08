// SPDX-License-Identifier: GPL-2.0
/*
 * sdkserdev_dt.c - describes, at run time, what a board's device tree would:
 * a UART (handled by 10-uart's sdkuart driver, line 1) with a sensor on it.
 *
 *	/sdk-uart@1 {
 *		compatible = "example,sdkuart";
 *		line = <1>;
 *		sensor {
 *			compatible = "example,sdkserdev";
 *			current-speed = <115200>;
 *		};
 *	};
 *
 * x86 has no firmware device tree, but with CONFIG_OF the kernel creates an
 * empty root (/sys/firmware/devicetree/base) that nodes can be added to: an
 * of_changeset builds the nodes atomically (CONFIG_OF_DYNAMIC). Applying it
 * sends OF_RECONFIG_CHANGE_ADD notifications: since the root is a populated
 * bus, of_platform_notify() creates the platform device for the new UART
 * node by itself (calling of_platform_device_create() here would return
 * NULL: the node is already OF_POPULATED), and reverting the changeset
 * removes it. A DT overlay (.dtbo, CONFIG_OF_OVERLAY) is the declarative way to do the
 * same thing.
 */
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>

static struct of_changeset sdkserdev_dt_cs;

static int __init sdkserdev_dt_init(void)
{
	struct of_changeset *cs = &sdkserdev_dt_cs;
	struct device_node *root, *uart, *sensor;
	struct platform_device *pdev;
	int ret;

	root = of_find_node_by_path("/");
	if (!root)
		return -ENODEV;		/* CONFIG_OF without a root node */
	of_changeset_init(cs);
	ret = -ENOMEM;
	uart = of_changeset_create_node(cs, root, "sdk-uart@1");
	if (!uart)
		goto err;
	sensor = of_changeset_create_node(cs, uart, "sensor");
	if (!sensor)
		goto err;
	ret = of_changeset_add_prop_string(cs, uart, "compatible", "example,sdkuart") ?:
	      of_changeset_add_prop_u32(cs, uart, "line", 1) ?:
	      of_changeset_add_prop_string(cs, sensor, "compatible", "example,sdkserdev") ?:
	      of_changeset_add_prop_u32(cs, sensor, "current-speed", 115200);
	if (ret)
		goto err;
	/* Apply: the nodes appear, the platform device is created and probed. */
	ret = of_changeset_apply(cs);
	if (ret)
		goto err;
	pdev = of_find_device_by_node(uart);
	pr_info("sdkserdev_dt: added %pOF, platform device %s\n", uart,
		pdev ? dev_name(&pdev->dev) : "(none)");
	platform_device_put(pdev);
	of_node_put(root);
	return 0;
err:
	of_changeset_destroy(cs);
	of_node_put(root);
	return ret;
}

static void __exit sdkserdev_dt_exit(void)
{
	/* Removes the nodes; the notifier unregisters the platform device. */
	of_changeset_revert(&sdkserdev_dt_cs);
	of_changeset_destroy(&sdkserdev_dt_cs);
}

module_init(sdkserdev_dt_init);
module_exit(sdkserdev_dt_exit);
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("SDK: device-tree nodes for a UART with a serdev sensor");
MODULE_LICENSE("GPL");
