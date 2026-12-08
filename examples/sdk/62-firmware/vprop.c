// SPDX-License-Identifier: GPL-2.0
/*
 * vprop.c - SDK template: a driver that takes its configuration from the
 * firmware description of the device through the unified device property
 * API (linux/property.h), so the SAME code works whether the device was
 * described by
 *   - a device tree node (here: applied at run time by an overlay),
 *   - an ACPI _DSD package (PRP0001 + "compatible" also matches of_match),
 *   - a software node (board code, see fw_board.c).
 *
 * Properties ("bindings"):
 *   label           string, required
 *   sample-rate-hz  u32, optional, default 10
 *   channels        u32 array, 1..8 entries, required
 *   low-power       boolean (present/absent)
 *
 * sysfs ABI:  summary (RO) - what the driver understood, one line
 *             fwnode  (RO) - "of", "acpi" or "swnode" + the node name
 */
#include <linux/acpi.h>
#include <linux/err.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/property.h>
#include <linux/sysfs.h>

#define VPROP_MAX_CH	8

struct vprop {
	const char *label;
	u32 rate;
	u32 channels[VPROP_MAX_CH];
	int nch;
	bool low_power;
};

static ssize_t summary_show(struct device *dev, struct device_attribute *attr,
			    char *buf)
{
	struct vprop *vp = dev_get_drvdata(dev);
	int i, n;

	n = sysfs_emit(buf, "label=%s rate=%u low-power=%d channels=",
		       vp->label, vp->rate, vp->low_power);
	for (i = 0; i < vp->nch; i++)
		n += sysfs_emit_at(buf, n, "%s%u", i ? "," : "",
				   vp->channels[i]);
	return n + sysfs_emit_at(buf, n, "\n");
}
static DEVICE_ATTR_RO(summary);

static ssize_t fwnode_show(struct device *dev, struct device_attribute *attr,
			   char *buf)
{
	struct fwnode_handle *fwnode = dev_fwnode(dev);
	const char *kind = "none";

	if (is_of_node(fwnode))
		kind = "of";
	else if (is_acpi_node(fwnode))
		kind = "acpi";
	else if (is_software_node(fwnode))
		kind = "swnode";
	return sysfs_emit(buf, "%s %pfwP\n", kind, fwnode);
}
static DEVICE_ATTR_RO(fwnode);

static struct attribute *vprop_attrs[] = {
	&dev_attr_summary.attr,
	&dev_attr_fwnode.attr,
	NULL
};
ATTRIBUTE_GROUPS(vprop);

static int vprop_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct vprop *vp;
	int ret;

	vp = devm_kzalloc(dev, sizeof(*vp), GFP_KERNEL);
	if (!vp)
		return -ENOMEM;

	/* Required string: the returned pointer lives as long as the node. */
	ret = device_property_read_string(dev, "label", &vp->label);
	if (ret)
		return dev_err_probe(dev, ret, "missing 'label'\n");

	/* Optional u32 with a default: ignore -EINVAL (absent). */
	vp->rate = 10;
	device_property_read_u32(dev, "sample-rate-hz", &vp->rate);
	if (!vp->rate || vp->rate > 1000)
		return dev_err_probe(dev, -EINVAL, "bad sample-rate-hz %u\n",
				     vp->rate);

	/* Array: a NULL buffer returns the number of elements first. */
	vp->nch = device_property_count_u32(dev, "channels");
	if (vp->nch <= 0 || vp->nch > VPROP_MAX_CH)
		return dev_err_probe(dev, vp->nch < 0 ? vp->nch : -EINVAL,
				     "need 1..%d 'channels'\n", VPROP_MAX_CH);
	ret = device_property_read_u32_array(dev, "channels", vp->channels,
					     vp->nch);
	if (ret)
		return ret;

	vp->low_power = device_property_read_bool(dev, "low-power");

	platform_set_drvdata(pdev, vp);
	dev_info(dev, "'%s' from %pfwP: %d channels at %u Hz\n", vp->label,
		 dev_fwnode(dev), vp->nch, vp->rate);
	return 0;
}

/* DT (and ACPI PRP0001) matching by compatible. */
static const struct of_device_id vprop_of_match[] = {
	{ .compatible = "example,vprop" },
	{ }
};
MODULE_DEVICE_TABLE(of, vprop_of_match);

/* Native ACPI matching by _HID (an example ID: use your vendor's). */
static const struct acpi_device_id vprop_acpi_match[] = {
	{ "EXMP0001" },
	{ }
};
MODULE_DEVICE_TABLE(acpi, vprop_acpi_match);

/* Board code / software nodes match by platform device name. */
static const struct platform_device_id vprop_ids[] = {
	{ .name = "vprop" },
	{ }
};
MODULE_DEVICE_TABLE(platform, vprop_ids);

static struct platform_driver vprop_driver = {
	.probe		= vprop_probe,
	.id_table	= vprop_ids,
	.driver		= {
		.name			= "vprop",
		.of_match_table		= vprop_of_match,
		.acpi_match_table	= vprop_acpi_match,
		.dev_groups		= vprop_groups,
	},
};
module_platform_driver(vprop_driver);

MODULE_DESCRIPTION("SDK template: firmware-agnostic device properties");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
