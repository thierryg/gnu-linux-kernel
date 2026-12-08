// SPDX-License-Identifier: GPL-2.0
/*
 * vprop_overlay.c - apply a device-tree overlay at run time, on x86.
 *
 * The overlay blob (.dtbo, built from vprop-overlay.dtso) is loaded with
 * request_firmware() - the firmware loader is the usual way to get any
 * blob from the file system into the kernel - and applied under the root
 * of the live tree with of_overlay_fdt_apply(). The new node then gets a
 * platform device, which binds to vprop.ko by its "compatible".
 *
 * On a DT platform the parent bus would already be populated and the OF
 * reconfiguration notifier would create the device by itself; on x86 the
 * (empty) root is not a populated bus, so this module creates it with
 * of_platform_device_create() if the notifier did not. The same scheme is
 * used to describe devices behind a PCI card with DT (CONFIG_PCI_DYNAMIC_OF_NODES).
 *
 * Module parameter: dtbo = firmware file name of the overlay.
 */
#include <linux/err.h>
#include <linux/firmware.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>

static char *dtbo = "example/vprop-overlay.dtbo";
module_param(dtbo, charp, 0444);
MODULE_PARM_DESC(dtbo, "overlay blob, relative to the firmware search path");

static int ovcs_id;
static struct platform_device *pdev;
static bool created;	/* we created pdev (not the OF notifier) */

static int __init vprop_overlay_init(void)
{
	const struct firmware *fw;
	struct device_node *np;
	int ret;

	ret = request_firmware(&fw, dtbo, NULL);
	if (ret)
		return ret;
	/* The blob is copied/unflattened: fw can be released right after. */
	ret = of_overlay_fdt_apply(fw->data, fw->size, &ovcs_id, NULL);
	release_firmware(fw);
	if (ret) {
		pr_err("vprop_overlay: apply failed: %d\n", ret);
		/* a failed apply may leave a partial changeset to remove */
		if (ovcs_id)
			of_overlay_remove(&ovcs_id);
		return ret;
	}
	pr_info("vprop_overlay: overlay changeset %d applied\n", ovcs_id);

	np = of_find_compatible_node(NULL, NULL, "example,vprop");
	if (!np) {
		ret = -ENODEV;
		goto err_remove;
	}
	pdev = of_find_device_by_node(np);	/* created by the notifier? */
	if (!pdev) {
		pdev = of_platform_device_create(np, NULL, NULL);
		created = true;
	}
	of_node_put(np);
	if (!pdev) {
		ret = -ENOMEM;
		goto err_remove;
	}
	pr_info("vprop_overlay: device %s (%s)\n", dev_name(&pdev->dev),
		created ? "created here" : "created by the OF notifier");
	return 0;

err_remove:
	of_overlay_remove(&ovcs_id);
	return ret;
}

static void __exit vprop_overlay_exit(void)
{
	if (created)
		of_platform_device_destroy(&pdev->dev, NULL);
	else
		put_device(&pdev->dev);	/* of_find_device_by_node() ref */
	of_overlay_remove(&ovcs_id);
	pr_info("vprop_overlay: overlay removed\n");
}

module_init(vprop_overlay_init);
module_exit(vprop_overlay_exit);

MODULE_DESCRIPTION("SDK: run-time device-tree overlay on a non-DT platform");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
