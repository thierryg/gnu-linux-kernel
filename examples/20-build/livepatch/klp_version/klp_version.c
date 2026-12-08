// SPDX-License-Identifier: GPL-2.0
/*
 * klp_version.c - a cumulative ("atomic replace") livepatch that replaces
 * the static function version_proc_show() of fs/proc/version.c, which
 * produces /proc/version.
 *
 * .replace = true: enabling this patch disables and replaces every
 * livepatch applied before it (for example samples/livepatch's
 * livepatch-sample.ko, which patches cmdline_proc_show()).
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/livepatch.h>
#include <linux/module.h>
#include <linux/seq_file.h>
#include <linux/utsname.h>

static int klp_version_proc_show(struct seq_file *m, void *v)
{
	seq_printf(m, "Linux version %s %s [livepatched by %s]\n",
		   utsname()->release, utsname()->version, THIS_MODULE->name);
	return 0;
}

static struct klp_func funcs[] = {
	{
		.old_name = "version_proc_show",
		.new_func = klp_version_proc_show,
	}, { }
};

static struct klp_object objs[] = {
	{
		/* .name == NULL: the function lives in vmlinux */
		.funcs = funcs,
	}, { }
};

static struct klp_patch patch = {
	.mod = THIS_MODULE,
	.objs = objs,
	.replace = true,
};

static int __init klp_version_init(void)
{
	return klp_enable_patch(&patch);
}

static void __exit klp_version_exit(void)
{
}

module_init(klp_version_init);
module_exit(klp_version_exit);
MODULE_DESCRIPTION("Cumulative livepatch for /proc/version");
MODULE_LICENSE("GPL");
MODULE_INFO(livepatch, "Y");
