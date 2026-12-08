// SPDX-License-Identifier: GPL-2.0
/*
 * nohook.c - what is left of the 2.4/2.6 "sys_call_table hooking" recipe.
 * This module is EXPECTED NOT TO LINK on 7.3: neither sys_call_table nor
 * kallsyms_lookup_name() (unexported since 5.7) is available to modules,
 * so modpost rejects it. run.sh shows the error. Do not "fix" it.
 */
#include <linux/module.h>
#include <linux/kallsyms.h>
#include <asm/syscall.h>

static int __init nohook_init(void)
{
	unsigned long table = kallsyms_lookup_name("sys_call_table");

	pr_info("nohook: table %lx, entry 0 %lx\n", table,
		(unsigned long)sys_call_table[0]);
	return 0;
}

static void __exit nohook_exit(void)
{
}

module_init(nohook_init);
module_exit(nohook_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Shows that sys_call_table hooking no longer links");
