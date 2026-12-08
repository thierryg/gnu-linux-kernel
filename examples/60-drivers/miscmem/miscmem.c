// SPDX-License-Identifier: GPL-2.0
/*
 * miscmem.c - a seekable 4 KiB memory "disk" as a misc device (/dev/miscmem).
 *
 * misc_register() is the shortest path to a character device: major 10
 * (MISC_MAJOR), a dynamic minor, the cdev and the /dev node are all handled
 * by drivers/char/misc.c. This one shows positional I/O: read/write at
 * *ppos and llseek (SEEK_SET/CUR/END) bounded by the buffer size.
 */
#include <linux/module.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/mutex.h>
#include <linux/uaccess.h>

#define MEM_SIZE 4096

static char mem[MEM_SIZE];
static DEFINE_MUTEX(mem_lock);

static ssize_t miscmem_read(struct file *f, char __user *buf, size_t len,
			    loff_t *ppos)
{
	ssize_t ret;

	mutex_lock(&mem_lock);
	/* Clamps to the buffer, copies, advances *ppos, returns 0 at the end. */
	ret = simple_read_from_buffer(buf, len, ppos, mem, MEM_SIZE);
	mutex_unlock(&mem_lock);
	return ret;
}

static ssize_t miscmem_write(struct file *f, const char __user *buf,
			     size_t len, loff_t *ppos)
{
	ssize_t ret;

	if (*ppos >= MEM_SIZE)
		return len ? -ENOSPC : 0;	/* like a full disk */
	mutex_lock(&mem_lock);
	ret = simple_write_to_buffer(mem, MEM_SIZE, ppos, buf, len);
	mutex_unlock(&mem_lock);
	return ret;
}

static loff_t miscmem_llseek(struct file *f, loff_t off, int whence)
{
	/* SEEK_END is relative to MEM_SIZE; positions outside are -EINVAL. */
	return fixed_size_llseek(f, off, whence, MEM_SIZE);
}

static const struct file_operations miscmem_fops = {
	.owner	= THIS_MODULE,
	.read	= miscmem_read,
	.write	= miscmem_write,
	.llseek	= miscmem_llseek,
};

static struct miscdevice miscmem_dev = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= "miscmem",
	.fops	= &miscmem_fops,
	.mode	= 0666,
};

/* module_misc_device() expands to the init/exit pair calling
 * misc_register() / misc_deregister(). */
module_misc_device(miscmem_dev);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Seekable 4 KiB misc device");
