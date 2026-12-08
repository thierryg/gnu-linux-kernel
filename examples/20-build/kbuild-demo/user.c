// SPDX-License-Identifier: GPL-2.0
/* user.c - kbd_user.ko: depends on kbd_core.ko through its exports */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/module.h>
#include <kbd.h>

MODULE_IMPORT_NS("KBD");

static int __init kbd_user_init(void)
{
	pr_info("kbd_add(2, 3) = %d, kbd_ns_magic() = %d\n",
		kbd_add(2, 3), kbd_ns_magic());
	return 0;
}

static void __exit kbd_user_exit(void)
{
	pr_info("unloaded\n");
}

module_init(kbd_user_init);
module_exit(kbd_user_exit);
MODULE_DESCRIPTION("Kbuild demo: user of kbd_core exports");
MODULE_LICENSE("GPL");
