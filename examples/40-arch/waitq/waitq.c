// SPDX-License-Identifier: GPL-2.0
/*
 * waitq.c - sleeping and waking up in the kernel (Part IV, wait queues).
 *
 * Two misc devices share one small buffer and one wait queue head:
 *   /dev/waitq         read() sleeps with wait_event_interruptible()
 *   /dev/waitq_manual  read() sleeps with the open-coded loop
 *                      prepare_to_wait() / schedule() / finish_wait()
 * write() appends to the buffer and calls wake_up_interruptible().
 * poll() and O_NONBLOCK are supported, so select/poll/epoll work.
 */
#include <linux/module.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/wait.h>
#include <linux/sched.h>
#include <linux/sched/signal.h>
#include <linux/mutex.h>
#include <linux/poll.h>
#include <linux/uaccess.h>
#include <linux/minmax.h>

#define BUF_SIZE 256

static DECLARE_WAIT_QUEUE_HEAD(waitq_head);	/* static initialization */
static DEFINE_MUTEX(buf_lock);			/* protects buf and buf_len */
static char buf[BUF_SIZE];
static size_t buf_len;

/* The wake-up condition: read locklessly, re-checked under the lock. */
static bool data_ready(void)
{
	return READ_ONCE(buf_len) > 0;
}

/* Copy up to @count bytes to user space; 0 means another reader won. */
static ssize_t take(char __user *ubuf, size_t count)
{
	ssize_t n;

	mutex_lock(&buf_lock);
	n = min(count, buf_len);
	if (n && copy_to_user(ubuf, buf, n)) {
		mutex_unlock(&buf_lock);
		return -EFAULT;
	}
	memmove(buf, buf + n, buf_len - n);
	WRITE_ONCE(buf_len, buf_len - n);
	mutex_unlock(&buf_lock);
	return n;
}

/* /dev/waitq: the wait_event_interruptible() macro does all the work. */
static ssize_t waitq_read(struct file *file, char __user *ubuf,
			  size_t count, loff_t *ppos)
{
	ssize_t n;

	if (!count)
		return 0;
	for (;;) {
		if (file->f_flags & O_NONBLOCK) {
			if (!data_ready())
				return -EAGAIN;
		} else {
			pr_info("waitq: pid %d (%s) goes to sleep\n",
				current->pid, current->comm);
			/* Returns -ERESTARTSYS if a signal interrupted the sleep */
			if (wait_event_interruptible(waitq_head, data_ready()))
				return -ERESTARTSYS;
			pr_info("waitq: pid %d woken up, condition true\n",
				current->pid);
		}
		n = take(ubuf, count);
		if (n)
			return n;
		/* Somebody else consumed the data first: sleep again. */
	}
}

/* /dev/waitq_manual: what wait_event_interruptible() expands to. */
static ssize_t waitq_manual_read(struct file *file, char __user *ubuf,
				 size_t count, loff_t *ppos)
{
	DEFINE_WAIT(wait);	/* entry with autoremove_wake_function */
	ssize_t n;

	if (!count)
		return 0;
	if ((file->f_flags & O_NONBLOCK) && !data_ready())
		return -EAGAIN;
	for (;;) {
		for (;;) {
			/* 1. queue ourselves and set TASK_INTERRUPTIBLE ... */
			prepare_to_wait(&waitq_head, &wait, TASK_INTERRUPTIBLE);
			/* 2. ... THEN test the condition (no lost wake-up) */
			if (data_ready())
				break;
			if (signal_pending(current)) {
				finish_wait(&waitq_head, &wait);
				return -ERESTARTSYS;
			}
			/* 3. give the CPU away until wake_up() */
			schedule();
		}
		/* 4. back to TASK_RUNNING, dequeue */
		finish_wait(&waitq_head, &wait);
		n = take(ubuf, count);
		if (n)
			return n;
	}
}

static ssize_t waitq_write(struct file *file, const char __user *ubuf,
			   size_t count, loff_t *ppos)
{
	size_t n;

	mutex_lock(&buf_lock);
	n = min(count, BUF_SIZE - buf_len);
	if (!n) {
		mutex_unlock(&buf_lock);
		return -ENOSPC;
	}
	if (copy_from_user(buf + buf_len, ubuf, n)) {
		mutex_unlock(&buf_lock);
		return -EFAULT;
	}
	WRITE_ONCE(buf_len, buf_len + n);
	mutex_unlock(&buf_lock);

	pr_info("waitq: pid %d wrote %zu bytes, sleepers: %s\n", current->pid,
		n, wq_has_sleeper(&waitq_head) ? "yes" : "no");
	/* Wakes all non-exclusive waiters (readers and pollers). */
	wake_up_interruptible(&waitq_head);
	return n;
}

static __poll_t waitq_poll(struct file *file, struct poll_table_struct *pt)
{
	__poll_t mask = 0;

	poll_wait(file, &waitq_head, pt);	/* register, never sleeps */
	if (data_ready())
		mask |= EPOLLIN | EPOLLRDNORM;
	if (READ_ONCE(buf_len) < BUF_SIZE)
		mask |= EPOLLOUT | EPOLLWRNORM;
	return mask;
}

static const struct file_operations waitq_fops = {
	.owner	= THIS_MODULE,
	.read	= waitq_read,
	.write	= waitq_write,
	.poll	= waitq_poll,
	.llseek	= noop_llseek,
};

static const struct file_operations waitq_manual_fops = {
	.owner	= THIS_MODULE,
	.read	= waitq_manual_read,
	.write	= waitq_write,
	.poll	= waitq_poll,
	.llseek	= noop_llseek,
};

static struct miscdevice waitq_dev = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= "waitq",
	.fops	= &waitq_fops,
	.mode	= 0666,
};

static struct miscdevice waitq_manual_dev = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= "waitq_manual",
	.fops	= &waitq_manual_fops,
	.mode	= 0666,
};

static int __init waitq_init(void)
{
	int ret = misc_register(&waitq_dev);

	if (ret)
		return ret;
	ret = misc_register(&waitq_manual_dev);
	if (ret) {
		misc_deregister(&waitq_dev);
		return ret;
	}
	pr_info("waitq: /dev/%s and /dev/%s ready\n", waitq_dev.name,
		waitq_manual_dev.name);
	return 0;
}

static void __exit waitq_exit(void)
{
	misc_deregister(&waitq_manual_dev);
	misc_deregister(&waitq_dev);
	pr_info("waitq: unloaded\n");
}

module_init(waitq_init);
module_exit(waitq_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("Wait queue demo: wait_event_interruptible, prepare_to_wait, wake_up");
