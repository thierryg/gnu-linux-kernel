// SPDX-License-Identifier: GPL-2.0
/*
 * sdkmisc.c - SDK template: a misc character device (/dev/sdkmisc), the
 * simplest way to give user space a device node: one minor of major 10,
 * created by devtmpfs/udev, no class or region to allocate.
 *
 * The device is a byte FIFO shared by all openers: write() appends (blocks
 * when full), read() consumes (blocks when empty), poll() reports both
 * directions, O_NONBLOCK gives -EAGAIN, and ioctl() reads statistics, resets
 * the FIFO or switches an "upper case" mode. A real driver keeps exactly this
 * skeleton and replaces the FIFO by the hardware (see 20-pci-edu for a misc
 * device on top of a PCI device).
 *
 * Locking: one mutex (sdkmisc.lock) protects the FIFO and the counters. It is
 * never held while sleeping in wait_event: readers/writers drop it, sleep on
 * a wait queue, and retake it (the classic loop in sdkmisc_read/write).
 */
#include <linux/ctype.h>
#include <linux/fs.h>
#include <linux/kfifo.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/poll.h>
#include <linux/sched/signal.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/wait.h>

#include "sdkmisc.h"

static unsigned int fifo_size = 4096;
module_param(fifo_size, uint, 0444);
MODULE_PARM_DESC(fifo_size, "FIFO size in bytes (rounded up to a power of 2)");

struct sdkmisc {
	struct miscdevice misc;
	struct mutex lock;		/* protects everything below */
	DECLARE_KFIFO_PTR(fifo, u8);
	bool upper;
	u64 bytes_in, bytes_out;
	u32 openers;
	wait_queue_head_t readq;	/* woken when data arrives */
	wait_queue_head_t writeq;	/* woken when room appears */
};

static struct sdkmisc sdkmisc_dev;

/*
 * open(): process context. file->private_data already points to the
 * struct miscdevice (set by misc_open); replace it by our structure.
 * nonseekable_open() marks the file as a stream (no file position).
 */
static int sdkmisc_open(struct inode *inode, struct file *file)
{
	struct sdkmisc *s = container_of(file->private_data, struct sdkmisc, misc);

	file->private_data = s;
	mutex_lock(&s->lock);
	s->openers++;
	mutex_unlock(&s->lock);
	return stream_open(inode, file);
}

/* release(): last close of this open file description (not of every fd). */
static int sdkmisc_release(struct inode *inode, struct file *file)
{
	struct sdkmisc *s = file->private_data;

	mutex_lock(&s->lock);
	s->openers--;
	mutex_unlock(&s->lock);
	return 0;
}

/*
 * read(): may sleep. Returns the number of bytes copied, 0 never (that would
 * mean end of file), -EAGAIN if O_NONBLOCK and empty, -ERESTARTSYS if a signal
 * interrupted the wait (the kernel restarts the call or returns -EINTR).
 */
static ssize_t sdkmisc_read(struct file *file, char __user *buf, size_t count,
			    loff_t *ppos)
{
	struct sdkmisc *s = file->private_data;
	unsigned int copied;
	int ret;

	if (!count)
		return 0;
	if (mutex_lock_interruptible(&s->lock))
		return -ERESTARTSYS;
	while (kfifo_is_empty(&s->fifo)) {
		mutex_unlock(&s->lock);
		if (file->f_flags & O_NONBLOCK)
			return -EAGAIN;
		if (wait_event_interruptible(s->readq, !kfifo_is_empty(&s->fifo)))
			return -ERESTARTSYS;
		if (mutex_lock_interruptible(&s->lock))
			return -ERESTARTSYS;
	}
	/* kfifo_to_user() copies straight from the FIFO; it may fault: no spinlock. */
	ret = kfifo_to_user(&s->fifo, buf, count, &copied);
	if (!ret)
		s->bytes_out += copied;
	mutex_unlock(&s->lock);
	if (ret)
		return ret;
	wake_up_interruptible(&s->writeq);
	return copied;
}

static ssize_t sdkmisc_write(struct file *file, const char __user *buf,
			     size_t count, loff_t *ppos)
{
	struct sdkmisc *s = file->private_data;
	unsigned int n, i;
	u8 tmp[64];
	ssize_t done = 0;

	if (mutex_lock_interruptible(&s->lock))
		return -ERESTARTSYS;
	while (done < count) {
		while (kfifo_is_full(&s->fifo)) {
			mutex_unlock(&s->lock);
			if (done)			/* partial write: report it */
				goto out;
			if (file->f_flags & O_NONBLOCK)
				return -EAGAIN;
			if (wait_event_interruptible(s->writeq, !kfifo_is_full(&s->fifo)))
				return -ERESTARTSYS;
			if (mutex_lock_interruptible(&s->lock))
				return -ERESTARTSYS;
		}
		n = min3(count - done, sizeof(tmp), (size_t)kfifo_avail(&s->fifo));
		if (copy_from_user(tmp, buf + done, n)) {
			mutex_unlock(&s->lock);
			return done ? done : -EFAULT;
		}
		if (s->upper)
			for (i = 0; i < n; i++)
				tmp[i] = toupper(tmp[i]);
		kfifo_in(&s->fifo, tmp, n);
		s->bytes_in += n;
		done += n;
		wake_up_interruptible(&s->readq);
	}
	mutex_unlock(&s->lock);
out:
	return done;
}

/*
 * poll(): never sleeps. poll_wait() registers the wait queues; the return
 * value says what is possible now. Called by poll/select/epoll.
 */
static __poll_t sdkmisc_poll(struct file *file, struct poll_table_struct *wait)
{
	struct sdkmisc *s = file->private_data;
	__poll_t mask = 0;

	poll_wait(file, &s->readq, wait);
	poll_wait(file, &s->writeq, wait);
	mutex_lock(&s->lock);
	if (!kfifo_is_empty(&s->fifo))
		mask |= EPOLLIN | EPOLLRDNORM;
	if (!kfifo_is_full(&s->fifo))
		mask |= EPOLLOUT | EPOLLWRNORM;
	mutex_unlock(&s->lock);
	return mask;
}

/*
 * unlocked_ioctl(): no big kernel lock since 2.6.36 (the old .ioctl is gone).
 * Unknown commands return -ENOTTY (not -EINVAL): that is what tells user space
 * "this device does not support that request".
 */
static long sdkmisc_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct sdkmisc *s = file->private_data;
	void __user *argp = (void __user *)arg;
	struct sdkmisc_stats st = {};
	u32 v;

	switch (cmd) {
	case SDKMISC_IOC_GET_STATS:
		mutex_lock(&s->lock);
		st.size = kfifo_size(&s->fifo);
		st.used = kfifo_len(&s->fifo);
		st.bytes_in = s->bytes_in;
		st.bytes_out = s->bytes_out;
		st.openers = s->openers;
		mutex_unlock(&s->lock);
		return copy_to_user(argp, &st, sizeof(st)) ? -EFAULT : 0;
	case SDKMISC_IOC_RESET:
		if (!capable(CAP_SYS_ADMIN))
			return -EPERM;
		mutex_lock(&s->lock);
		kfifo_reset(&s->fifo);
		s->bytes_in = 0;
		s->bytes_out = 0;
		mutex_unlock(&s->lock);
		wake_up_interruptible(&s->writeq);
		return 0;
	case SDKMISC_IOC_SET_UPPER:
		if (get_user(v, (u32 __user *)argp))
			return -EFAULT;
		if (v > 1)
			return -EINVAL;
		mutex_lock(&s->lock);
		s->upper = v;
		mutex_unlock(&s->lock);
		return 0;
	default:
		return -ENOTTY;
	}
}

static const struct file_operations sdkmisc_fops = {
	.owner = THIS_MODULE,		/* pins the module while a file is open */
	.open = sdkmisc_open,
	.release = sdkmisc_release,
	.read = sdkmisc_read,
	.write = sdkmisc_write,
	.poll = sdkmisc_poll,
	.unlocked_ioctl = sdkmisc_ioctl,
	.compat_ioctl = compat_ptr_ioctl,	/* layout is 32/64-bit clean */
	.llseek = noop_llseek,
};

/* A sysfs attribute on the misc device: /sys/class/misc/sdkmisc/used. */
static ssize_t used_show(struct device *dev, struct device_attribute *attr,
			 char *buf)
{
	unsigned int used;

	mutex_lock(&sdkmisc_dev.lock);
	used = kfifo_len(&sdkmisc_dev.fifo);
	mutex_unlock(&sdkmisc_dev.lock);
	return sysfs_emit(buf, "%u\n", used);
}
static DEVICE_ATTR_RO(used);

static struct attribute *sdkmisc_attrs[] = {
	&dev_attr_used.attr,
	NULL
};
ATTRIBUTE_GROUPS(sdkmisc);

static int __init sdkmisc_init(void)
{
	struct sdkmisc *s = &sdkmisc_dev;
	int ret;

	if (fifo_size < 16 || fifo_size > 1 << 20)
		return -EINVAL;
	mutex_init(&s->lock);
	init_waitqueue_head(&s->readq);
	init_waitqueue_head(&s->writeq);
	ret = kfifo_alloc(&s->fifo, fifo_size, GFP_KERNEL);
	if (ret)
		return ret;

	s->misc.minor = MISC_DYNAMIC_MINOR;
	s->misc.name = "sdkmisc";		/* /dev/sdkmisc */
	s->misc.fops = &sdkmisc_fops;
	s->misc.groups = sdkmisc_groups;
	s->misc.mode = 0666;			/* devtmpfs mode; udev rules may override */
	/* Register LAST: the node is usable as soon as misc_register() returns. */
	ret = misc_register(&s->misc);
	if (ret) {
		kfifo_free(&s->fifo);
		return ret;
	}
	pr_info("sdkmisc: /dev/%s, minor %d, fifo %u bytes\n", s->misc.name,
		s->misc.minor, kfifo_size(&s->fifo));
	return 0;
}

static void __exit sdkmisc_exit(void)
{
	/* Unregister FIRST: no new open() after this; open files pin the module. */
	misc_deregister(&sdkmisc_dev.misc);
	kfifo_free(&sdkmisc_dev.fifo);
}

module_init(sdkmisc_init);
module_exit(sdkmisc_exit);
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("SDK template: misc character device (FIFO, poll, ioctl)");
MODULE_LICENSE("GPL");
