// SPDX-License-Identifier: GPL-2.0
/*
 * kdt_consumer.c - uses the three symbols of kdt_provider.ko.
 * modpost resolves them through ../provider/Module.symvers
 * (KBUILD_EXTRA_SYMBOLS); depmod records the dependency in modules.dep.
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/module.h>
#include "../provider/kdt_provider.h"

static int __init consumer_init(void)
{
	kdt_hello(10);
	pr_info("kdt_add(2, 3) = %d, provider calls = %u\n", kdt_add(2, 3),
		kdt_calls());
	return 0;
}

static void __exit consumer_exit(void)
{
	kdt_hello(20);
}

module_init(consumer_init);
module_exit(consumer_exit);

MODULE_LICENSE("GPL");
MODULE_IMPORT_NS("KDT_DEMO");
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("Symbol export demo: consumer");
