// SPDX-License-Identifier: GPL-2.0
/*
 * params.c - every module_param() flavor of the 7.3 kernel.
 *
 * Load with e.g. "insmod params.ko whom=universe howmany=2 nums=1,2,3",
 * read and write them in /sys/module/params/parameters/, see them with
 * "modinfo -p params.ko".
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/string.h>

/* Scalar types: the type name selects param_ops_<type> and is type-checked. */
static unsigned char p_byte = 0x7f;
module_param(p_byte, byte, 0644);
MODULE_PARM_DESC(p_byte, "unsigned char");
static short p_short = -2;
module_param(p_short, short, 0644);
MODULE_PARM_DESC(p_short, "short");
static unsigned short p_ushort = 2;
module_param(p_ushort, ushort, 0644);
MODULE_PARM_DESC(p_ushort, "unsigned short");
static int howmany = 1;
module_param(howmany, int, 0644);
MODULE_PARM_DESC(howmany, "how many greetings (int)");
static unsigned int p_uint = 4;
module_param(p_uint, uint, 0644);
MODULE_PARM_DESC(p_uint, "unsigned int");
static long p_long = -5;
module_param(p_long, long, 0644);
MODULE_PARM_DESC(p_long, "long");
static unsigned long p_ulong = 6;
module_param(p_ulong, ulong, 0644);
MODULE_PARM_DESC(p_ulong, "unsigned long");
static unsigned long long p_ullong = 1ULL << 40;
module_param(p_ullong, ullong, 0644);
MODULE_PARM_DESC(p_ullong, "unsigned long long");
static unsigned int p_hex = 0xcafe;
module_param(p_hex, hexint, 0644);
MODULE_PARM_DESC(p_hex, "unsigned int shown in hex (hexint)");
static bool p_bool = true;
module_param(p_bool, bool, 0644);
MODULE_PARM_DESC(p_bool, "bool (y/n/1/0)");
static bool p_invbool;
module_param(p_invbool, invbool, 0444);
MODULE_PARM_DESC(p_invbool, "inverted bool: p_invbool=1 stores false");
static int p_bint = 1;
module_param(p_bint, bint, 0644);
MODULE_PARM_DESC(p_bint, "int that only accepts boolean values");

/* charp: the kernel kstrdup()s the value and frees it on unload. */
static char *whom = "world";
module_param(whom, charp, 0644);
MODULE_PARM_DESC(whom, "who to greet (charp)");

/* string: copied into a fixed buffer, length checked at load time. */
static char tag[8] = "none";
module_param_string(tag, tag, sizeof(tag), 0644);
MODULE_PARM_DESC(tag, "string copied into char[8]");

/* Array: nums=1,2,3 ; nr_nums receives the count. */
static int nums[4] = { 10, 20 };
static unsigned int nr_nums = 2;
module_param_array(nums, int, &nr_nums, 0644);
MODULE_PARM_DESC(nums, "up to 4 ints");

/* External name "debug_level", internal variable "dbg". */
static int dbg;
module_param_named(debug_level, dbg, int, 0600);
MODULE_PARM_DESC(debug_level, "named parameter (root-only in sysfs)");

/* Hidden: perm 0 means no sysfs file, settable only at load time. */
static int secret = 42;
module_param(secret, int, 0);
MODULE_PARM_DESC(secret, "load-time only, no sysfs entry");

/* Callback parameter: validated range, side effect on every write. */
static unsigned int rate = 100;

static int rate_set(const char *val, const struct kernel_param *kp)
{
	unsigned int v;
	int ret;

	ret = kstrtouint(val, 0, &v);
	if (ret)
		return ret;
	if (v < 1 || v > 1000)
		return -ERANGE;
	pr_info("rate: %u -> %u\n", *(unsigned int *)kp->arg, v);
	*(unsigned int *)kp->arg = v;
	return 0;
}

static int rate_get(char *buf, const struct kernel_param *kp)
{
	return sysfs_emit(buf, "%u Hz\n", *(unsigned int *)kp->arg);
}

static const struct kernel_param_ops rate_ops = {
	.set = rate_set,
	.get = rate_get,
};
module_param_cb(rate, &rate_ops, &rate, 0644);
MODULE_PARM_DESC(rate, "sampling rate in Hz, 1..1000 (callback)");

static int __init params_init(void)
{
	unsigned int i;

	for (i = 0; i < howmany; i++)
		pr_info("(%u) Hello, %s\n", i, whom);
	pr_info("byte=%u short=%d ushort=%u uint=%u long=%ld ulong=%lu\n",
		p_byte, p_short, p_ushort, p_uint, p_long, p_ulong);
	pr_info("ullong=%llu hex=%#x bool=%d invbool=%d bint=%d tag=%s\n",
		p_ullong, p_hex, p_bool, p_invbool, p_bint, tag);
	for (i = 0; i < nr_nums; i++)
		pr_info("nums[%u]=%d\n", i, nums[i]);
	pr_info("debug_level=%d secret=%d rate=%u\n", dbg, secret, rate);
	return 0;
}

static void __exit params_exit(void)
{
	pr_info("Goodbye, %s (rate %u)\n", whom, rate);
}

module_init(params_init);
module_exit(params_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("All module parameter types");
