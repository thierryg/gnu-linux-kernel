// SPDX-License-Identifier: GPL-2.0
/*
 * fmsg.c - message-queue character driver, the KDT2010 "file_msg" example
 * (slides 200-204) ported to kernel 7.3.
 *
 * Each write() queues one message (at most FMSG_MAX - 1 bytes); each read()
 * dequeues the oldest message, NUL included. An empty queue reads as EOF.
 *
 * What changed since the 2.6 original:
 *   <asm/uaccess.h>, <asm/semaphore.h>  -> <linux/uaccess.h>, struct mutex
 *   DECLARE_MUTEX + down_interruptible   -> DEFINE_MUTEX + mutex_lock_interruptible
 *   kmem_cache_create(6 args)           -> KMEM_CACHE() (5-argument function)
 *   hand-made singly linked list        -> struct list_head
 *   manual mknod                        -> class + device_create (devtmpfs/udev)
 *   read/write returned int             -> ssize_t, buffers tagged __user
 */
#include <linux/module.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/slab.h>
#include <linux/list.h>
#include <linux/mutex.h>
#include <linux/uaccess.h>

#define FMSG_MAX 64

struct fmsg {
	struct list_head node;
	size_t len;			/* including the trailing NUL */
	char data[FMSG_MAX];
};

static int major;			/* 0: dynamic, as "numero" in the slide */
module_param(major, int, 0444);
MODULE_PARM_DESC(major, "major number to request (0 = allocate one)");

static dev_t fmsg_devt;
static struct cdev fmsg_cdev;
static struct kmem_cache *fmsg_cache;
static LIST_HEAD(fmsg_queue);
static DEFINE_MUTEX(fmsg_lock);
static unsigned int fmsg_count;

static const struct class fmsg_class = {
	.name = "fmsg",
};

static ssize_t fmsg_read(struct file *filp, char __user *buf, size_t len,
			 loff_t *ppos)
{
	struct fmsg *m;
	ssize_t ret;

	if (mutex_lock_interruptible(&fmsg_lock))
		return -ERESTARTSYS;
	m = list_first_entry_or_null(&fmsg_queue, struct fmsg, node);
	ret = 0;			/* empty queue: end of file */
	if (!m)
		goto out;
	ret = -EINVAL;			/* the whole message must fit */
	if (len < m->len)
		goto out;
	ret = -EFAULT;
	if (copy_to_user(buf, m->data, m->len))
		goto out;
	ret = m->len;
	list_del(&m->node);
	fmsg_count--;
	kmem_cache_free(fmsg_cache, m);
out:
	mutex_unlock(&fmsg_lock);
	return ret;
}

static ssize_t fmsg_write(struct file *filp, const char __user *buf,
			  size_t len, loff_t *ppos)
{
	struct fmsg *m;

	if (len >= FMSG_MAX)
		return -EINVAL;
	m = kmem_cache_alloc(fmsg_cache, GFP_KERNEL);
	if (!m)
		return -ENOMEM;
	if (copy_from_user(m->data, buf, len)) {
		kmem_cache_free(fmsg_cache, m);
		return -EFAULT;
	}
	m->data[len] = '\0';
	m->len = len + 1;

	if (mutex_lock_interruptible(&fmsg_lock)) {
		kmem_cache_free(fmsg_cache, m);
		return -ERESTARTSYS;
	}
	list_add_tail(&m->node, &fmsg_queue);
	fmsg_count++;
	mutex_unlock(&fmsg_lock);
	return len;
}

static const struct file_operations fmsg_fops = {
	.owner = THIS_MODULE,
	.read = fmsg_read,
	.write = fmsg_write,
};

static int __init fmsg_init(void)
{
	struct device *dev;
	int err;

	if (major) {
		fmsg_devt = MKDEV(major, 0);
		err = register_chrdev_region(fmsg_devt, 1, "fmsg");
	} else {
		err = alloc_chrdev_region(&fmsg_devt, 0, 1, "fmsg");
	}
	if (err)
		return err;

	fmsg_cache = KMEM_CACHE(fmsg, 0);
	err = -ENOMEM;
	if (!fmsg_cache)
		goto out_region;

	cdev_init(&fmsg_cdev, &fmsg_fops);
	err = cdev_add(&fmsg_cdev, fmsg_devt, 1);
	if (err)
		goto out_cache;

	err = class_register(&fmsg_class);
	if (err)
		goto out_cdev;
	/* Emits a KOBJ_ADD uevent; devtmpfs creates /dev/fmsg0 right away. */
	dev = device_create(&fmsg_class, NULL, fmsg_devt, NULL, "fmsg0");
	if (IS_ERR(dev)) {
		err = PTR_ERR(dev);
		goto out_class;
	}
	pr_info("fmsg: registered %d:%d\n", MAJOR(fmsg_devt), MINOR(fmsg_devt));
	return 0;

out_class:
	class_unregister(&fmsg_class);
out_cdev:
	cdev_del(&fmsg_cdev);
out_cache:
	kmem_cache_destroy(fmsg_cache);
out_region:
	unregister_chrdev_region(fmsg_devt, 1);
	return err;
}

static void __exit fmsg_exit(void)
{
	struct fmsg *m, *tmp;

	device_destroy(&fmsg_class, fmsg_devt);
	class_unregister(&fmsg_class);
	cdev_del(&fmsg_cdev);
	list_for_each_entry_safe(m, tmp, &fmsg_queue, node)
		kmem_cache_free(fmsg_cache, m);
	kmem_cache_destroy(fmsg_cache);
	unregister_chrdev_region(fmsg_devt, 1);
	pr_info("fmsg: unloaded (%u messages dropped)\n", fmsg_count);
}

module_init(fmsg_init);
module_exit(fmsg_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Message-queue character device (KDT2010 file_msg, 7.3 port)");
