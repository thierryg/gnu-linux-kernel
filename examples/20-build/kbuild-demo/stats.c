// SPDX-License-Identifier: GPL-2.0
/* stats.c - only linked into kbd_core.ko when CONFIG_DEBUG_FS=y */
#include <linux/debugfs.h>
#include <kbd.h>

static struct dentry *kbd_dir;
static u32 kbd_answer = 42;

void kbd_stats_init(void)
{
	kbd_dir = debugfs_create_dir("kbd_core", NULL);
	debugfs_create_u32("answer", 0444, kbd_dir, &kbd_answer);
}

void kbd_stats_exit(void)
{
	debugfs_remove(kbd_dir);
}
