// SPDX-License-Identifier: GPL-2.0
/*
 * kasan_demo.c - three classic memory bugs for KASAN (build it against
 * /opt/linux-kasan, boot that kernel with kasan_multi_shot):
 *
 *   echo oob    > /sys/kernel/debug/kasan_demo/trigger  slab-out-of-bounds write
 *   echo uaf    > ...                                  slab-use-after-free read
 *   echo global > ...                                  global-out-of-bounds read
 *
 * KASAN reports and the kernel goes on (kasan.fault=report, the default).
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/module.h>
#include <linux/debugfs.h>
#include <linux/fs.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/uaccess.h>

struct sample {
	u32 seq;
	char tag[12];
};

static struct dentry *dir;
static volatile size_t off = 0;		/* volatile: defeat compile-time checks */
static char global_buf[10];

static noinline void kasan_oob(void)
{
	char *p = kmalloc(13, GFP_KERNEL);

	if (!p)
		return;
	pr_info("kmalloc(13) = %px, writing p[13]\n", p);
	p[13 + off] = 'x';		/* 13 is one past the end: byte-exact */
	kfree(p);
}

static noinline void kasan_uaf(void)
{
	struct sample *s = kzalloc(sizeof(*s), GFP_KERNEL);

	if (!s)
		return;
	s->seq = 7;
	kfree(s);
	pr_info("freed, reading s->seq: %u\n", READ_ONCE(s->seq));
}

static noinline void kasan_global(void)
{
	pr_info("global_buf[10] = %d\n", READ_ONCE(global_buf[10 + off]));
}

static ssize_t trigger_write(struct file *f, const char __user *ubuf,
			     size_t len, loff_t *ppos)
{
	char cmd[16];

	if (len >= sizeof(cmd))
		return -EINVAL;
	if (copy_from_user(cmd, ubuf, len))
		return -EFAULT;
	cmd[len] = '\0';
	strim(cmd);
	if (!strcmp(cmd, "oob"))
		kasan_oob();
	else if (!strcmp(cmd, "uaf"))
		kasan_uaf();
	else if (!strcmp(cmd, "global"))
		kasan_global();
	else
		return -EINVAL;
	return len;
}

static const struct file_operations trigger_fops = {
	.owner = THIS_MODULE,
	.write = trigger_write,
};

static int __init kasan_demo_init(void)
{
	dir = debugfs_create_dir("kasan_demo", NULL);
	debugfs_create_file("trigger", 0200, dir, NULL, &trigger_fops);
	return 0;
}

static void __exit kasan_demo_exit(void)
{
	debugfs_remove(dir);
}

module_init(kasan_demo_init);
module_exit(kasan_demo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("KASAN out-of-bounds and use-after-free demo");
