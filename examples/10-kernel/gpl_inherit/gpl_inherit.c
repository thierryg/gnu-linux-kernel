// SPDX-License-Identifier: GPL-2.0
/*
 * gpl_inherit.c - a GPL module that only uses the proprietary prop_lib
 * symbol: it loads, but inherits the 'P' taint (see /sys/module/.../taint).
 */
#include <linux/module.h>
#include "prop_lib.h"

static int __init gpl_inherit_init(void)
{
	pr_info("gpl_inherit: prop_lib_answer() = %d\n", prop_lib_answer());
	return 0;
}

static void __exit gpl_inherit_exit(void)
{
	pr_info("gpl_inherit: unloaded\n");
}

module_init(gpl_inherit_init);
module_exit(gpl_inherit_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("GPL module using a symbol of a proprietary module");
