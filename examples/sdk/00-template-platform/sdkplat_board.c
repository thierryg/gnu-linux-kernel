// SPDX-License-Identifier: GPL-2.0
/*
 * sdkplat_board.c - the "board" for sdkplat.c: declares the platform device
 * that a device tree, an ACPI table or an MFD parent would declare on real
 * hardware, with:
 *   - an interrupt line: a simulated one (irq_domain_create_sim()), since a PC
 *     has no free wire to give; it behaves like a real line for the driver;
 *   - firmware properties in a software node ("label", "period-ms"), read by
 *     the driver with device_property_read_*(), exactly as it would read
 *     them from DT or ACPI _DSD.
 *
 * The device tree equivalent would be:
 *
 *	sampler@40001000 {
 *		compatible = "example,sdkplat";
 *		reg = <0x40001000 0x14>;
 *		interrupts = <GIC_SPI 42 IRQ_TYPE_LEVEL_HIGH>;
 *		label = "board-sampler";
 *		period-ms = <5>;
 *	};
 *
 * Loading this module creates "sdkplat.0"; unloading it removes the device
 * (the driver's remove() runs first).
 */
#include <linux/irq.h>
#include <linux/irq_sim.h>
#include <linux/irqdomain.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/property.h>

static unsigned int ndevs = 1;
module_param(ndevs, uint, 0444);
MODULE_PARM_DESC(ndevs, "number of sdkplat devices to create (1..4)");

#define SDKPLAT_BOARD_MAX 4

static struct irq_domain *sdkplat_board_domain;
static struct platform_device *sdkplat_board_pdev[SDKPLAT_BOARD_MAX];

static const struct property_entry sdkplat_board_props[] = {
	PROPERTY_ENTRY_STRING("label", "board-sampler"),
	PROPERTY_ENTRY_U32("period-ms", 5),
	{ }
};

static void sdkplat_board_cleanup(void)
{
	int i;

	for (i = SDKPLAT_BOARD_MAX - 1; i >= 0; i--) {
		struct platform_device *pdev = sdkplat_board_pdev[i];

		if (!pdev)
			continue;
		platform_device_unregister(pdev);
		irq_dispose_mapping(irq_find_mapping(sdkplat_board_domain, i));
		sdkplat_board_pdev[i] = NULL;
	}
	if (sdkplat_board_domain)
		irq_domain_remove_sim(sdkplat_board_domain);
}

static int __init sdkplat_board_init(void)
{
	int i, irq, ret;

	if (ndevs < 1 || ndevs > SDKPLAT_BOARD_MAX)
		return -EINVAL;

	/* An interrupt controller with ndevs simulated lines. */
	sdkplat_board_domain = irq_domain_create_sim(NULL, ndevs);
	if (IS_ERR(sdkplat_board_domain))
		return PTR_ERR(sdkplat_board_domain);

	for (i = 0; i < ndevs; i++) {
		struct resource res;
		struct platform_device_info info = {
			.name = "sdkplat",
			.id = i,
			.res = &res,
			.num_res = 1,
			.properties = sdkplat_board_props,	/* deep-copied */
		};
		struct platform_device *pdev;

		irq = irq_create_mapping(sdkplat_board_domain, i);
		if (!irq) {
			ret = -ENXIO;
			goto err;
		}
		res = DEFINE_RES_IRQ_NAMED(irq, "sample");
		pdev = platform_device_register_full(&info);
		if (IS_ERR(pdev)) {
			irq_dispose_mapping(irq);
			ret = PTR_ERR(pdev);
			goto err;
		}
		sdkplat_board_pdev[i] = pdev;
		pr_info("sdkplat_board: created %s with irq %d\n",
			dev_name(&pdev->dev), irq);
	}
	return 0;
err:
	sdkplat_board_cleanup();
	return ret;
}

static void __exit sdkplat_board_exit(void)
{
	sdkplat_board_cleanup();
}

module_init(sdkplat_board_init);
module_exit(sdkplat_board_exit);
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("SDK template: board code declaring sdkplat devices");
MODULE_LICENSE("GPL");
