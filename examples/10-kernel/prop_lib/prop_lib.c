// SPDX-License-Identifier: GPL-2.0
/*
 * prop_lib.c - a "Proprietary" module that exports a symbol.
 *
 * Any module that links against prop_lib_answer() inherits the 'P' taint
 * (inherit_taint() in kernel/module/main.c); a module that *also* uses a
 * GPL-only symbol is refused: GPL-only code may not be glued to proprietary
 * code through a shim module.
 */
#include <linux/module.h>
#include "prop_lib.h"

int prop_lib_answer(void)
{
	return 42;
}
EXPORT_SYMBOL(prop_lib_answer);

static int __init prop_lib_init(void)
{
	pr_info("prop_lib: loaded, exports prop_lib_answer()\n");
	return 0;
}

static void __exit prop_lib_exit(void)
{
	pr_info("prop_lib: unloaded\n");
}

module_init(prop_lib_init);
module_exit(prop_lib_exit);
MODULE_LICENSE("Proprietary");
MODULE_DESCRIPTION("Proprietary module exporting a symbol");
