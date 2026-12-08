// SPDX-License-Identifier: GPL-2.0
/* sub/kbd_sub.c - a module built from a subdirectory of the M= tree */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/module.h>

static int __init kbd_sub_init(void)
{
	pr_info("loaded (basename %s)\n", KBUILD_BASENAME);
	return 0;
}

static void __exit kbd_sub_exit(void)
{
}

module_init(kbd_sub_init);
module_exit(kbd_sub_exit);
MODULE_DESCRIPTION("Kbuild demo: module in a subdirectory");
MODULE_LICENSE("GPL");
