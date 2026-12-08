// SPDX-License-Identifier: GPL-2.0
/*
 * vpwm_board.c - "board file" for 57-pwm: adds two device tree nodes at run
 * time with an OF changeset, equivalent to this DT fragment:
 *
 *	vpwm: pwm-controller {
 *		compatible = "example,vpwm";
 *		#pwm-cells = <3>;
 *	};
 *	buzzer {
 *		compatible = "example,vbuzzer";
 *		pwms = <&vpwm 1 1000000 0>;	// channel 1, 1 ms, normal
 *		pwm-names = "buzzer";
 *	};
 *
 * Why not software nodes, as in 50-gpio and 56-led? pwm_get() looks up DT,
 * then ACPI, then a pwm_lookup table; software-node references are not
 * supported for PWMs in 7.3, and pwm_add_table() is not exported to modules
 * (board code calling it must be built in). With CONFIG_OF, even x86 has a
 * live device tree (an empty root when firmware provides none), and
 * CONFIG_OF_DYNAMIC lets a module add nodes to it: the drivers then see a
 * genuine DT binding.
 */
#include <linux/err.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>

/* An arbitrary phandle value; checked for uniqueness at load time. */
#define VPWM_PHANDLE	0x5dc00001

/* Two changesets: the provider must be attached before its phandle is set. */
static struct of_changeset vpwm_cs, buzzer_cs;
static struct device_node *pwm_np, *buzzer_np;
static struct platform_device *pwm_pdev, *buzzer_pdev;

/* The provider node: compatible, #pwm-cells, phandle. */
static int vpwm_board_build_pwm(struct device_node *root)
{
	int ret;

	pwm_np = of_changeset_create_node(&vpwm_cs, root, "pwm-controller");
	if (!pwm_np)
		return -ENOMEM;
	ret = of_changeset_add_prop_string(&vpwm_cs, pwm_np, "compatible",
					   "example,vpwm");
	ret = ret ?: of_changeset_add_prop_u32(&vpwm_cs, pwm_np, "#pwm-cells", 3);
	ret = ret ?: of_changeset_add_prop_u32(&vpwm_cs, pwm_np, "phandle",
					       VPWM_PHANDLE);
	return ret;
}

/* The consumer node: compatible, pwms = <&vpwm 1 1000000 0>, pwm-names. */
static int vpwm_board_build_buzzer(struct device_node *root)
{
	static const char *const names[] = { "buzzer" };
	const u32 pwms[] = { VPWM_PHANDLE, 1, 1000000, 0 };
	int ret;

	buzzer_np = of_changeset_create_node(&buzzer_cs, root, "buzzer");
	if (!buzzer_np)
		return -ENOMEM;
	ret = of_changeset_add_prop_string(&buzzer_cs, buzzer_np, "compatible",
					   "example,vbuzzer");
	ret = ret ?: of_changeset_add_prop_u32_array(&buzzer_cs, buzzer_np,
						     "pwms", pwms,
						     ARRAY_SIZE(pwms));
	ret = ret ?: of_changeset_add_prop_string_array(&buzzer_cs, buzzer_np,
							"pwm-names", names,
							ARRAY_SIZE(names));
	return ret;
}

/*
 * Create the platform device of a node, unless the OF platform notifier
 * already did it (it does for children of a populated bus).
 */
static struct platform_device *vpwm_board_pdev(struct device_node *np)
{
	struct platform_device *pdev;

	pdev = of_find_device_by_node(np);	/* takes a reference */
	if (pdev)
		return pdev;
	pdev = of_platform_device_create(np, NULL, NULL);
	if (!pdev)
		return ERR_PTR(-ENODEV);
	get_device(&pdev->dev);			/* same refcount as above */
	return pdev;
}

static void vpwm_board_put_pdev(struct platform_device *pdev)
{
	if (IS_ERR_OR_NULL(pdev))
		return;
	of_platform_device_destroy(&pdev->dev, NULL);
	put_device(&pdev->dev);
}

static int __init vpwm_board_init(void)
{
	struct device_node *root, *np;
	int ret;

	root = of_find_node_by_path("/");
	if (!root) {
		pr_err("vpwm_board: no live device tree (CONFIG_OF?)\n");
		return -ENODEV;
	}
	np = of_find_node_by_phandle(VPWM_PHANDLE);
	if (np) {
		of_node_put(np);
		of_node_put(root);
		return -EEXIST;
	}

	/* 1. The provider node. */
	of_changeset_init(&vpwm_cs);
	ret = vpwm_board_build_pwm(root);
	if (ret)
		goto err_destroy_pwm;
	ret = of_changeset_apply(&vpwm_cs);
	if (ret)
		goto err_destroy_pwm;
	/*
	 * A changeset attaches a node BEFORE adding its properties, so
	 * __of_attach_node() saw no "phandle" property and set phandle 0.
	 * Set it now, before any node refers to it (DT overlays get their
	 * phandles resolved when the blob is unflattened instead).
	 */
	pwm_np->phandle = VPWM_PHANDLE;
	pwm_pdev = vpwm_board_pdev(pwm_np);
	if (IS_ERR(pwm_pdev)) {
		ret = PTR_ERR(pwm_pdev);
		goto err_revert_pwm;
	}

	/* 2. The consumer node, which references the provider's phandle. */
	of_changeset_init(&buzzer_cs);
	ret = vpwm_board_build_buzzer(root);
	if (ret)
		goto err_destroy_buzzer;
	ret = of_changeset_apply(&buzzer_cs);
	if (ret)
		goto err_destroy_buzzer;
	buzzer_pdev = vpwm_board_pdev(buzzer_np);
	if (IS_ERR(buzzer_pdev)) {
		ret = PTR_ERR(buzzer_pdev);
		goto err_revert_buzzer;
	}
	of_node_put(root);
	pr_info("vpwm_board: added %pOF and %pOF\n", pwm_np, buzzer_np);
	return 0;

err_revert_buzzer:
	of_changeset_revert(&buzzer_cs);
err_destroy_buzzer:
	of_changeset_destroy(&buzzer_cs);
	vpwm_board_put_pdev(pwm_pdev);
err_revert_pwm:
	of_changeset_revert(&vpwm_cs);
err_destroy_pwm:
	of_changeset_destroy(&vpwm_cs);
	of_node_put(root);
	return ret;
}

static void __exit vpwm_board_exit(void)
{
	/* Consumer first: it holds a channel of the controller. */
	vpwm_board_put_pdev(buzzer_pdev);
	of_changeset_revert(&buzzer_cs);
	of_changeset_destroy(&buzzer_cs);
	vpwm_board_put_pdev(pwm_pdev);
	of_changeset_revert(&vpwm_cs);
	of_changeset_destroy(&vpwm_cs);
}

module_init(vpwm_board_init);
module_exit(vpwm_board_exit);

MODULE_DESCRIPTION("SDK: board code adding vpwm and buzzer DT nodes at run time");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
