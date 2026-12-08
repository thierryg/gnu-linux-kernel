// SPDX-License-Identifier: GPL-2.0
/*
 * kdemo_dkms.c - a module shipped as a DKMS package: the same source is
 * rebuilt by "dkms build" for each installed kernel.
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/module.h>
#include <linux/utsname.h>
#include <generated/utsrelease.h>

static char *greeting = "hello";
module_param(greeting, charp, 0444);
MODULE_PARM_DESC(greeting, "Word printed at load time");

static int __init kdemo_dkms_init(void)
{
	/* UTS_RELEASE: kernel the module was built for; utsname(): running */
	pr_info("%s: built for %s, running on %s\n", greeting, UTS_RELEASE,
		utsname()->release);
	return 0;
}

static void __exit kdemo_dkms_exit(void)
{
	pr_info("unloaded\n");
}

module_init(kdemo_dkms_init);
module_exit(kdemo_dkms_exit);
MODULE_DESCRIPTION("DKMS packaging demonstration module");
MODULE_VERSION("1.0");
MODULE_LICENSE("GPL");
