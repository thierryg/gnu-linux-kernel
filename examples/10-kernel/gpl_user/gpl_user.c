// SPDX-License-Identifier: GPL-2.0
/*
 * gpl_user.c - a GPL module that uses a symbol of the proprietary prop_lib
 * module AND a GPL-only kernel symbol (ktime_get). The loader refuses it:
 * either "module using GPL-only symbols uses symbols ... from proprietary
 * module", or, if prop_lib_answer is resolved first (the module inherits
 * 'P'), "Unknown symbol ktime_get". The order follows the ELF symbol table.
 */
#include <linux/module.h>
#include <linux/timekeeping.h>
#include "prop_lib.h"

static int __init gpl_user_init(void)
{
	pr_info("gpl_user: answer=%d at %lld ns\n", prop_lib_answer(),
		ktime_get());
	return 0;
}

static void __exit gpl_user_exit(void)
{
}

module_init(gpl_user_init);
module_exit(gpl_user_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("GPL module mixing a proprietary and a GPL-only symbol");
