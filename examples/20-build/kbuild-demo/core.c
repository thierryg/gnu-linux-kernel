// SPDX-License-Identifier: GPL-2.0
/* core.c - first object of the composite module kbd_core.ko */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/module.h>
#include <kbd.h>

int kbd_add(int a, int b)
{
	return kbd_helper_double(a) / 2 + b;
}
EXPORT_SYMBOL_GPL(kbd_add);

/* Exported in the "KBD" symbol namespace: importers need MODULE_IMPORT_NS. */
int kbd_ns_magic(void)
{
	return 42;
}
EXPORT_SYMBOL_NS_GPL(kbd_ns_magic, "KBD");

static int __init kbd_core_init(void)
{
	pr_info("version %s, built from %s objects: core helpers%s\n",
		KBD_VERSION, KBUILD_MODNAME,
		IS_ENABLED(CONFIG_DEBUG_FS) ? " stats" : "");
	kbd_stats_init();
	return 0;
}

static void __exit kbd_core_exit(void)
{
	kbd_stats_exit();
	pr_info("unloaded\n");
}

module_init(kbd_core_init);
module_exit(kbd_core_exit);
MODULE_DESCRIPTION("Kbuild demo: composite module exporting symbols");
MODULE_LICENSE("GPL");
