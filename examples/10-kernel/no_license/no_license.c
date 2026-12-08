// SPDX-License-Identifier: GPL-2.0
/*
 * no_license.c - a module without MODULE_LICENSE().
 *
 * modpost (scripts/mod/modpost.c) reports "missing MODULE_LICENSE()" as an
 * error, so the build of this module fails on purpose.
 */
#include <linux/module.h>

static int __init no_license_init(void)
{
	return 0;
}
module_init(no_license_init);
MODULE_DESCRIPTION("Module without MODULE_LICENSE()");
