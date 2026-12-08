// SPDX-License-Identifier: GPL-2.0
/*
 * ring.c - "scull-like" character driver: NR_RINGS byte rings (/dev/ring0..),
 * each a FIFO with blocking read/write (wait queues), O_NONBLOCK, poll/select,
 * SIGIO (fasync) and an ioctl interface (ring_ioctl.h).
 *
 * Model: alloc_chrdev_region() + one cdev per minor, each embedded with its
 * struct device and registered with cdev_device_add() (4.12+): the cdev and
 * the /dev node (created by devtmpfs, then udev) appear together.
 */
#include <linux/module.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/slab.h>
#include <linux/mutex.h>
#include <linux/wait.h>
#include <linux/poll.h>
#include <linux/sched/signal.h>
#include <linux/uaccess.h>
#include <linux/compat.h>
#include "ring_ioctl.h"

#define NR_RINGS 2

static unsigned int size = 4096;
module_param(size, uint, 0444);
MODULE_PARM_DESC(size, "initial capacity of each ring in bytes");

struct ring_dev {
	struct device dev;		/* sysfs object, owns the lifetime */
	struct cdev cdev;
	struct mutex lock;		/* protects everything below */
	char *buf;
	u32 size, head, tail, count;	/* write at head, read at tail */
	struct ring_stats stats;
	wait_queue_head_t readq, writeq;
	struct fasync_struct *async;	/* SIGIO subscribers */
};

static dev_t ring_base;
static struct ring_dev *rings[NR_RINGS];

static char *ring_devnode(const struct device *dev, umode_t *mode)
{
	if (mode)
		*mode = 0666;		/* devtmpfs creates the node rw for all */
	return NULL;			/* keep the default name */
}

static const struct class ring_class = {
	.name = "ring",
	.devnode = ring_devnode,
};

static int ring_open(struct inode *inode, struct file *filp)
{
	filp->private_data = container_of(inode->i_cdev, struct ring_dev, cdev);
	/* A FIFO has no position: FMODE_STREAM, lseek() fails with ESPIPE. */
	return stream_open(inode, filp);
}

static int ring_fasync(int fd, struct file *filp, int on)
{
	struct ring_dev *r = filp->private_data;

	return fasync_helper(fd, filp, on, &r->async);
}

static int ring_release(struct inode *inode, struct file *filp)
{
	ring_fasync(-1, filp, 0);	/* drop this file from the SIGIO list */
	return 0;
}

static ssize_t ring_read(struct file *filp, char __user *ubuf, size_t len,
			 loff_t *ppos)
{
	struct ring_dev *r = filp->private_data;
	size_t chunk;

	if (mutex_lock_interruptible(&r->lock))
		return -ERESTARTSYS;
	while (r->count == 0) {
		mutex_unlock(&r->lock);
		if (filp->f_flags & O_NONBLOCK)
			return -EAGAIN;
		r->stats.read_waits++;	/* racy statistics: good enough */
		if (wait_event_interruptible(r->readq, READ_ONCE(r->count)))
			return -ERESTARTSYS;	/* signal: let the VFS restart */
		if (mutex_lock_interruptible(&r->lock))
			return -ERESTARTSYS;
	}
	/* Copy at most up to the end of the buffer: one copy_to_user(). */
	chunk = min3(len, (size_t)r->count, (size_t)(r->size - r->tail));
	if (copy_to_user(ubuf, r->buf + r->tail, chunk)) {
		mutex_unlock(&r->lock);
		return -EFAULT;
	}
	r->tail = (r->tail + chunk) % r->size;
	r->count -= chunk;
	r->stats.bytes_out += chunk;
	mutex_unlock(&r->lock);

	wake_up_interruptible(&r->writeq);
	kill_fasync(&r->async, SIGIO, POLL_OUT);
	return chunk;
}

static ssize_t ring_write(struct file *filp, const char __user *ubuf,
			  size_t len, loff_t *ppos)
{
	struct ring_dev *r = filp->private_data;
	size_t chunk;

	if (mutex_lock_interruptible(&r->lock))
		return -ERESTARTSYS;
	while (r->count == r->size) {
		mutex_unlock(&r->lock);
		if (filp->f_flags & O_NONBLOCK)
			return -EAGAIN;
		r->stats.write_waits++;
		if (wait_event_interruptible(r->writeq,
					     READ_ONCE(r->count) < READ_ONCE(r->size)))
			return -ERESTARTSYS;
		if (mutex_lock_interruptible(&r->lock))
			return -ERESTARTSYS;
	}
	chunk = min3(len, (size_t)(r->size - r->count),
		     (size_t)(r->size - r->head));
	if (copy_from_user(r->buf + r->head, ubuf, chunk)) {
		mutex_unlock(&r->lock);
		return -EFAULT;
	}
	r->head = (r->head + chunk) % r->size;
	r->count += chunk;
	r->stats.bytes_in += chunk;
	mutex_unlock(&r->lock);

	wake_up_interruptible(&r->readq);
	kill_fasync(&r->async, SIGIO, POLL_IN);
	return chunk;			/* a short write is legal */
}

static __poll_t ring_poll(struct file *filp, struct poll_table_struct *wait)
{
	struct ring_dev *r = filp->private_data;
	__poll_t mask = 0;

	/* Register on both queues; poll_wait() never sleeps. */
	poll_wait(filp, &r->readq, wait);
	poll_wait(filp, &r->writeq, wait);
	mutex_lock(&r->lock);
	if (r->count)
		mask |= EPOLLIN | EPOLLRDNORM;
	if (r->count < r->size)
		mask |= EPOLLOUT | EPOLLWRNORM;
	mutex_unlock(&r->lock);
	return mask;
}

static long ring_resize(struct ring_dev *r, u32 newsize)
{
	char *nbuf;

	if (newsize < 16 || newsize > (1U << 20))
		return -EINVAL;
	nbuf = kzalloc(newsize, GFP_KERNEL);
	if (!nbuf)
		return -ENOMEM;
	mutex_lock(&r->lock);
	if (r->count) {
		mutex_unlock(&r->lock);
		kfree(nbuf);
		return -EBUSY;
	}
	kfree(r->buf);
	r->buf = nbuf;
	r->size = newsize;
	r->head = r->tail = 0;
	mutex_unlock(&r->lock);
	wake_up_interruptible(&r->writeq);
	return 0;
}

static long ring_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
	struct ring_dev *r = filp->private_data;
	void __user *uarg = (void __user *)arg;
	struct ring_stats st;
	u32 val;

	/* Reject foreign commands early: wrong "type" or number = ENOTTY. */
	if (_IOC_TYPE(cmd) != RING_IOC_MAGIC || _IOC_NR(cmd) > RING_IOC_MAXNR)
		return -ENOTTY;

	switch (cmd) {
	case RING_IOCRESET:
		mutex_lock(&r->lock);
		r->head = r->tail = r->count = 0;
		mutex_unlock(&r->lock);
		wake_up_interruptible(&r->writeq);
		return 0;
	case RING_IOCGSIZE:
		return put_user(READ_ONCE(r->size), (u32 __user *)uarg);
	case RING_IOCGCOUNT:
		return put_user(READ_ONCE(r->count), (u32 __user *)uarg);
	case RING_IOCGSTATS:
		/* copy_to_user() calls access_ok() itself; shown for the record. */
		if (!access_ok(uarg, sizeof(st)))
			return -EFAULT;
		mutex_lock(&r->lock);
		st = r->stats;
		mutex_unlock(&r->lock);
		return copy_to_user(uarg, &st, sizeof(st)) ? -EFAULT : 0;
	case RING_IOCSSIZE:
		if (get_user(val, (u32 __user *)uarg))
			return -EFAULT;
		return ring_resize(r, val);
	}
	return -ENOTTY;			/* not -EINVAL: "inappropriate ioctl" */
}

static const struct file_operations ring_fops = {
	.owner		= THIS_MODULE,
	.open		= ring_open,
	.release	= ring_release,
	.read		= ring_read,
	.write		= ring_write,
	.poll		= ring_poll,
	.fasync		= ring_fasync,
	.unlocked_ioctl	= ring_ioctl,
	/* Pointer arguments, same layout in 32/64 bit: convert the pointer. */
	.compat_ioctl	= compat_ptr_ioctl,
};

static void ring_dev_release(struct device *dev)
{
	struct ring_dev *r = container_of(dev, struct ring_dev, dev);

	kfree(r->buf);
	kfree(r);
}

static int ring_create(int i)
{
	struct ring_dev *r;
	int err;

	r = kzalloc(sizeof(*r), GFP_KERNEL);
	if (!r)
		return -ENOMEM;
	r->buf = kzalloc(size, GFP_KERNEL);
	if (!r->buf) {
		kfree(r);
		return -ENOMEM;
	}
	r->size = size;
	mutex_init(&r->lock);
	init_waitqueue_head(&r->readq);
	init_waitqueue_head(&r->writeq);

	device_initialize(&r->dev);	/* from here, put_device() frees r */
	r->dev.class = &ring_class;
	r->dev.devt = MKDEV(MAJOR(ring_base), i);
	r->dev.release = ring_dev_release;
	err = dev_set_name(&r->dev, "ring%d", i);
	if (err)
		goto out_put;
	cdev_init(&r->cdev, &ring_fops);
	r->cdev.owner = THIS_MODULE;
	err = cdev_device_add(&r->cdev, &r->dev);
	if (err)
		goto out_put;
	rings[i] = r;
	return 0;
out_put:
	put_device(&r->dev);
	return err;
}

static void ring_destroy_all(void)
{
	int i;

	for (i = 0; i < NR_RINGS; i++) {
		if (!rings[i])
			continue;
		cdev_device_del(&rings[i]->cdev, &rings[i]->dev);
		put_device(&rings[i]->dev);
		rings[i] = NULL;
	}
}

static int __init ring_init(void)
{
	int i, err;

	if (size < 16 || size > (1U << 20))
		return -EINVAL;
	err = alloc_chrdev_region(&ring_base, 0, NR_RINGS, "ring");
	if (err)
		return err;
	err = class_register(&ring_class);
	if (err)
		goto out_region;
	for (i = 0; i < NR_RINGS; i++) {
		err = ring_create(i);
		if (err)
			goto out_devs;
	}
	pr_info("ring: %d devices, major %d, %u bytes each\n",
		NR_RINGS, MAJOR(ring_base), size);
	return 0;
out_devs:
	ring_destroy_all();
	class_unregister(&ring_class);
out_region:
	unregister_chrdev_region(ring_base, NR_RINGS);
	return err;
}

static void __exit ring_exit(void)
{
	ring_destroy_all();
	class_unregister(&ring_class);
	unregister_chrdev_region(ring_base, NR_RINGS);
}

module_init(ring_init);
module_exit(ring_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Blocking ring-buffer character devices with poll, fasync, ioctl");
