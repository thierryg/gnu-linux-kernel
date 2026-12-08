// SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause
/*
 * dual_ok.c - a module declared "Dual BSD/GPL".
 *
 * "Dual BSD/GPL" is one of the six strings that license_is_gpl_compatible()
 * accepts, so this module may use symbols exported with EXPORT_SYMBOL_GPL()
 * (ktime_get() here) and does not set the 'P' taint flag.
 */
#include <linux/module.h>
#include <linux/timekeeping.h>

static int __init dual_ok_init(void)
{
	pr_info("dual_ok: loaded, ktime_get() = %lld ns (GPL-only symbol)\n",
		ktime_get());
	return 0;
}

static void __exit dual_ok_exit(void)
{
	pr_info("dual_ok: unloaded\n");
}

module_init(dual_ok_init);
module_exit(dual_ok_exit);
MODULE_LICENSE("Dual BSD/GPL");
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("GPL-compatible module that uses a GPL-only symbol");
