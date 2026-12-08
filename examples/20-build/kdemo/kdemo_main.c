// SPDX-License-Identifier: GPL-2.0
/*
 * kdemo_main.c - Kconfig/Kbuild demonstration driver.
 *
 * Every CONFIG_KDEMO_* symbol of kdemo/Kconfig is used here in one of the
 * three ways C code sees Kconfig: #ifdef / IS_ENABLED() for bool and
 * tristate symbols, and plain macros for int and string symbols.
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/crc32.h>
#include <linux/debugfs.h>
#include <linux/init.h>
#include <linux/module.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/string.h>
#include "kdemo.h"

#ifdef CONFIG_KDEMO_LANG_FR
#define KDEMO_HELLO "bonjour"
#else
#define KDEMO_HELLO "hello"
#endif

static struct dentry *kdemo_dbg;
static u32 kdemo_repeat = CONFIG_KDEMO_REPEAT;

static int kdemo_show(struct seq_file *m, void *v)
{
	kdemo_stats_inc();
	seq_printf(m, "%s from kdemo [%s]\n", KDEMO_HELLO, CONFIG_KDEMO_TAG);
	seq_printf(m, "built-in: %d, module: %d, stats: %d, reads: %lu\n",
		   IS_BUILTIN(CONFIG_KDEMO), IS_MODULE(CONFIG_KDEMO),
		   IS_ENABLED(CONFIG_KDEMO_STATS), kdemo_stats_get());
	return 0;
}

static int __init kdemo_init(void)
{
	const char *tag = CONFIG_KDEMO_TAG;
	int i;

	for (i = 0; i < CONFIG_KDEMO_REPEAT; i++)
		pr_info("%s #%d [%s] crc32=%08x (%s)\n", KDEMO_HELLO, i, tag,
			crc32_le(~0, tag, strlen(tag)), KDEMO_BUILD_DIR);

	if (!proc_create_single("kdemo", 0444, NULL, kdemo_show))
		return -ENOMEM;

	if (IS_ENABLED(CONFIG_KDEMO_DEBUGFS)) {
		kdemo_dbg = debugfs_create_dir("kdemo", NULL);
		debugfs_create_u32("repeat", 0444, kdemo_dbg, &kdemo_repeat);
	}
	return 0;
}

static void __exit kdemo_exit(void)
{
	debugfs_remove(kdemo_dbg);
	remove_proc_entry("kdemo", NULL);
}

module_init(kdemo_init);
module_exit(kdemo_exit);
MODULE_DESCRIPTION("Kconfig/Kbuild demonstration driver");
MODULE_LICENSE("GPL");
