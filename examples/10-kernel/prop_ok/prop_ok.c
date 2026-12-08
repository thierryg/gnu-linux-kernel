// SPDX-License-Identifier: GPL-2.0
/*
 * prop_ok.c - a module that *declares* a proprietary license.
 *
 * Demonstration only: the file itself is GPL-2.0 (see the SPDX line); the
 * MODULE_LICENSE() string is what the module loader checks. A non
 * GPL-compatible string sets TAINT_PROPRIETARY_MODULE ('P') and restricts
 * the module to symbols exported with plain EXPORT_SYMBOL(): _printk()
 * and jiffies are such symbols, so this module loads.
 */
#include <linux/module.h>
#include <linux/jiffies.h>

static int __init prop_ok_init(void)
{
	pr_info("prop_ok: loaded at jiffies=%lu (only EXPORT_SYMBOL symbols)\n",
		jiffies);
	return 0;
}

static void __exit prop_ok_exit(void)
{
	pr_info("prop_ok: unloaded\n");
}

module_init(prop_ok_init);
module_exit(prop_ok_exit);
MODULE_LICENSE("Proprietary");
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("Module declaring a proprietary license (taints P)");
