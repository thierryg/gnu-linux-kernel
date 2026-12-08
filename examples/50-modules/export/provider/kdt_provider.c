// SPDX-License-Identifier: GPL-2.0
/*
 * kdt_provider.c - exports three symbols, one per export flavor:
 *   kdt_hello  EXPORT_SYMBOL          usable by any module
 *   kdt_add    EXPORT_SYMBOL_GPL      only by GPL-compatible modules
 *   kdt_calls  EXPORT_SYMBOL_NS_GPL   only by modules that also say
 *                                     MODULE_IMPORT_NS("KDT_DEMO")
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/atomic.h>
#include <linux/export.h>
#include <linux/module.h>
#include "kdt_provider.h"

static atomic_t calls = ATOMIC_INIT(0);

void kdt_hello(int number)
{
	atomic_inc(&calls);
	pr_info("Hello, the number is %d\n", number);
}
EXPORT_SYMBOL(kdt_hello);

int kdt_add(int a, int b)
{
	atomic_inc(&calls);
	return a + b;
}
EXPORT_SYMBOL_GPL(kdt_add);

unsigned int kdt_calls(void)
{
	return atomic_read(&calls);
}
EXPORT_SYMBOL_NS_GPL(kdt_calls, "KDT_DEMO");

static int __init provider_init(void)
{
	pr_info("loaded\n");
	return 0;
}

static void __exit provider_exit(void)
{
	pr_info("unloaded after %u calls\n", kdt_calls());
}

module_init(provider_init);
module_exit(provider_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("Symbol export demo: provider");
