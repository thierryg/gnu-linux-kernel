// SPDX-License-Identifier: GPL-2.0
/*
 * dyndbg_demo.c - pr_debug() call sites controlled at run time through
 * /proc/dynamic_debug/control (CONFIG_DYNAMIC_DEBUG).
 * Writing a number to /sys/module/dyndbg_demo/parameters/poke runs
 * dd_parse() then dd_apply(); their pr_debug() lines print only when
 * enabled with "+p" (per module, file, function, line or format).
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/kernel.h>

static unsigned int counter;

static noinline int dd_parse(char *val, unsigned int *out)
{
	int ret = kstrtouint(val, 0, out);

	pr_debug("dd_parse: '%s' -> %u (ret %d)\n", strim(val), *out, ret);
	return ret;
}

static noinline void dd_apply(unsigned int v)
{
	counter += v;
	pr_debug("dd_apply: counter is now %u\n", counter);
}

static int poke_set(const char *val, const struct kernel_param *kp)
{
	char buf[16];
	unsigned int v;
	int ret;

	strscpy(buf, val, sizeof(buf));
	ret = dd_parse(buf, &v);
	if (ret)
		return ret;
	dd_apply(v);
	return 0;
}

static const struct kernel_param_ops poke_ops = {
	.set = poke_set,
	.get = param_get_uint,
};
module_param_cb(poke, &poke_ops, &counter, 0644);
MODULE_PARM_DESC(poke, "write N: parse and add N to the counter (pr_debug traces)");

static int __init dyndbg_demo_init(void)
{
	pr_debug("init: this line appears only with dyndbg=+p at load time\n");
	pr_info("loaded\n");
	return 0;
}

static void __exit dyndbg_demo_exit(void)
{
	pr_info("unloaded, counter=%u\n", counter);
}

module_init(dyndbg_demo_init);
module_exit(dyndbg_demo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("dynamic debug demo");
