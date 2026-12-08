// SPDX-License-Identifier: GPL-2.0
/*
 * oops_demo.c - provoke kernel bugs on demand, to learn to read the reports.
 *
 *   echo null  > /sys/kernel/debug/oops_demo/trigger   NULL dereference: oops
 *   echo bug   > ...                                   BUG(): oops "kernel BUG at"
 *   echo warn  > ...                                   WARN(): backtrace, taint W
 *   echo once  > ...                                   WARN_ON_ONCE(): first time only
 *   echo ubsan > ...                                   array index out of bounds
 *   echo kfence > ...                                  out-of-bounds read on a
 *                                                      KFENCE-guarded object
 *
 * With panic_on_oops=0 (the default) an oops kills only the writing task:
 * the machine keeps running, tainted 'D'. Never do this on a system you care about.
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/module.h>
#include <linux/debugfs.h>
#include <linux/fs.h>
#include <linux/slab.h>
#include <linux/kfence.h>
#include <linux/delay.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/mm.h>

struct demo_dev {
	int id;
	char name[16];
};

static struct dentry *dir;
static int table[4];
static volatile int bad_index = 4;	/* volatile: hide the bug from the compiler */
static struct demo_dev *volatile no_dev;	/* NULL, hidden from the compiler */

static noinline int demo_read_id(struct demo_dev *d)
{
	return d->id + 1;		/* d == NULL: page fault at address 0x0 */
}

static noinline void demo_kfence(void)
{
	volatile char *p;
	char c;
	int i;

	/* KFENCE guards one allocation every kfence.sample_interval ms */
	for (i = 0; i < 20000; i++) {
		p = kmalloc(32, GFP_KERNEL);
		if (!p)
			return;
		/* KFENCE puts an object at the start or at the end of its
		 * page; only the right-aligned ones have the guard page
		 * right after their last byte. */
		if (is_kfence_address((void *)p) &&
		    PAGE_ALIGNED((unsigned long)p + 32))
			break;
		kfree((void *)p);
		p = NULL;
		usleep_range(500, 1000);
	}
	if (!p) {
		pr_info("no KFENCE allocation after %d tries\n", i);
		return;
	}
	pr_info("allocation #%d is KFENCE-guarded and right-aligned, reading p[32]\n", i);
	c = p[32 + (bad_index - 4)];	/* one byte past the end */
	pr_info("read 0x%02x (KFENCE reported it, execution goes on)\n", c);
	kfree((void *)p);
}

static ssize_t trigger_write(struct file *f, const char __user *ubuf,
			     size_t len, loff_t *off)
{
	char cmd[16];

	if (len >= sizeof(cmd))
		return -EINVAL;
	if (copy_from_user(cmd, ubuf, len))
		return -EFAULT;
	cmd[len] = '\0';
	strim(cmd);

	if (!strcmp(cmd, "null")) {
		pr_info("dereferencing a NULL struct pointer\n");
		pr_info("id=%d\n", demo_read_id(no_dev));
	} else if (!strcmp(cmd, "bug")) {
		BUG_ON(len > 0);
	} else if (!strcmp(cmd, "warn")) {
		WARN(1, "oops_demo: unexpected state %d\n", 42);
	} else if (!strcmp(cmd, "once")) {
		WARN_ON_ONCE(len > 0);
	} else if (!strcmp(cmd, "ubsan")) {
		table[bad_index] = 1;	/* writes table[4]: one past the end */
		pr_info("table[%d] written\n", bad_index);
	} else if (!strcmp(cmd, "kfence")) {
		demo_kfence();
	} else {
		return -EINVAL;
	}
	return len;
}

static const struct file_operations trigger_fops = {
	.owner = THIS_MODULE,
	.write = trigger_write,
};

static int __init oops_demo_init(void)
{
	dir = debugfs_create_dir("oops_demo", NULL);
	/* _unsafe: no debugfs refcount, so a task that dies inside
	 * trigger_write() does not block debugfs_remove() at rmmod */
	debugfs_create_file_unsafe("trigger", 0200, dir, NULL, &trigger_fops);
	pr_info("ready: write null|bug|warn|once|ubsan|kfence to trigger\n");
	return 0;
}

static void __exit oops_demo_exit(void)
{
	debugfs_remove(dir);
}

module_init(oops_demo_init);
module_exit(oops_demo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("trigger oops, BUG, WARN, UBSAN and KFENCE reports");
