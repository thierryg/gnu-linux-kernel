// SPDX-License-Identifier: GPL-2.0
/*
 * kdt_noimport.c - deliberately broken: uses a namespaced symbol without
 * MODULE_IMPORT_NS(). modpost rejects it at build time (run.sh shows the
 * error); "make nsdeps" would add the missing line.
 */
#include <linux/module.h>
#include "../provider/kdt_provider.h"

static int __init noimport_init(void)
{
	return kdt_calls() > 1000 ? -EINVAL : 0;
}
module_init(noimport_init);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Missing MODULE_IMPORT_NS demo");
