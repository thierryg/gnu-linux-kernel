// SPDX-License-Identifier: GPL-2.0
/*
 * hello.c - the smallest useful module: init/exit entry points and metadata.
 *
 * Modern form of the 2010 "hello1" skeleton: pr_fmt() prefixes every message
 * with the module name, __init code is freed once loading succeeded, and
 * __exit code is dropped entirely when the module is built in.
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/init.h>
#include <linux/module.h>
#include <linux/printk.h>

static int __init hello_init(void)
{
	pr_info("Hello, world (module %s, %u refs)\n", THIS_MODULE->name,
		module_refcount(THIS_MODULE));
	return 0;		/* a negative errno here aborts the load */
}

static void __exit hello_exit(void)
{
	pr_info("Goodbye\n");
}

module_init(hello_init);
module_exit(hello_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("Minimal hello-world module");
MODULE_VERSION("1.0");
