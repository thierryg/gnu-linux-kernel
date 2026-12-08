// SPDX-License-Identifier: GPL-2.0
/*
 * kdt_cmisc.c - the C twin of kdt_rust_misc.rs, for a line-by-line
 * comparison. A misc device whose every open() gets private state:
 * an int (ioctl GET/SET) and a byte buffer (write replaces it, read
 * returns it), protected by a mutex.
 */
#include <linux/cleanup.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include "kdt_misc_ioctl.h"

#define KDT_MISC_MAX	4096

struct kdt_misc {
	struct mutex lock;	/* protects value, buf, len */
	struct device *dev;
	s32 value;
	char *buf;
	size_t len;
};

static struct miscdevice kdt_misc_dev;

static int kdt_misc_open(struct inode *inode, struct file *file)
{
	struct kdt_misc *m = kzalloc(sizeof(*m), GFP_KERNEL);

	if (!m)
		return -ENOMEM;
	mutex_init(&m->lock);
	m->dev = kdt_misc_dev.this_device;
	file->private_data = m;
	dev_info(m->dev, "open\n");
	return 0;
}

static int kdt_misc_release(struct inode *inode, struct file *file)
{
	struct kdt_misc *m = file->private_data;

	dev_info(m->dev, "release\n");
	kfree(m->buf);
	mutex_destroy(&m->lock);
	kfree(m);
	return 0;
}

static ssize_t kdt_misc_read(struct file *file, char __user *ubuf,
			     size_t count, loff_t *ppos)
{
	struct kdt_misc *m = file->private_data;

	guard(mutex)(&m->lock);
	return simple_read_from_buffer(ubuf, count, ppos, m->buf, m->len);
}

static ssize_t kdt_misc_write(struct file *file, const char __user *ubuf,
			      size_t count, loff_t *ppos)
{
	struct kdt_misc *m = file->private_data;
	char *nbuf;

	if (count > KDT_MISC_MAX)
		return -EFBIG;
	nbuf = memdup_user(ubuf, count);
	if (IS_ERR(nbuf))
		return PTR_ERR(nbuf);

	guard(mutex)(&m->lock);
	kfree(m->buf);
	m->buf = nbuf;
	m->len = count;
	*ppos = 0;		/* next read starts at the new contents */
	return count;
}

static long kdt_misc_ioctl(struct file *file, unsigned int cmd,
			   unsigned long arg)
{
	struct kdt_misc *m = file->private_data;
	s32 __user *uval = (s32 __user *)arg;
	s32 v;

	switch (cmd) {
	case KDT_MISC_HELLO:
		dev_info(m->dev, "hello from C\n");
		return 0;
	case KDT_MISC_GET_VALUE:
		scoped_guard(mutex, &m->lock)
			v = m->value;
		return put_user(v, uval);
	case KDT_MISC_SET_VALUE:
		if (get_user(v, uval))
			return -EFAULT;
		scoped_guard(mutex, &m->lock)
			m->value = v;
		return 0;
	default:
		return -ENOTTY;
	}
}

static const struct file_operations kdt_misc_fops = {
	.owner = THIS_MODULE,
	.open = kdt_misc_open,
	.release = kdt_misc_release,
	.read = kdt_misc_read,
	.write = kdt_misc_write,
	.unlocked_ioctl = kdt_misc_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
};

static struct miscdevice kdt_misc_dev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "kdt-c-misc",
	.fops = &kdt_misc_fops,
};

static int __init kdt_misc_init(void)
{
	pr_info("kdt_cmisc: registering /dev/%s\n", kdt_misc_dev.name);
	return misc_register(&kdt_misc_dev);
}

static void __exit kdt_misc_exit(void)
{
	misc_deregister(&kdt_misc_dev);
}

module_init(kdt_misc_init);
module_exit(kdt_misc_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("C misc device, twin of kdt_rust_misc");
