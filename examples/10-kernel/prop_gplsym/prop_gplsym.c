// SPDX-License-Identifier: GPL-2.0
/*
 * prop_gplsym.c - a "Proprietary" module that calls a GPL-only symbol.
 *
 * modpost refuses to build it ("GPL-incompatible module ... uses GPL-only
 * symbol 'ktime_get'"). To show the run-time check too, run.sh builds it a
 * second time with -DDEMO_GPL (license "GPL") and then rewrites the license string
 * of the .ko to "Proprietary" (set-license.py): the module loader refuses it,
 * because for a P-tainted module find_exported_symbol_in_section() skips every
 * KSYM_FLAG_GPL_ONLY symbol, so ktime_get is reported as an unknown symbol.
 */
#include <linux/module.h>
#include <linux/timekeeping.h>

static int __init prop_gplsym_init(void)
{
	pr_info("prop_gplsym: ktime_get() = %lld\n", ktime_get());
	return 0;
}

static void __exit prop_gplsym_exit(void)
{
}

module_init(prop_gplsym_init);
module_exit(prop_gplsym_exit);
#ifdef DEMO_GPL		/* only to get past modpost, see run.sh */
MODULE_LICENSE("GPL");
#else
MODULE_LICENSE("Proprietary");
#endif
MODULE_DESCRIPTION("Proprietary module using EXPORT_SYMBOL_GPL ktime_get()");
