// SPDX-License-Identifier: GPL-2.0
/*
 * usage.c - the module reference count (the 2.4 "usage counter").
 *
 * Two ways to hold a reference on this module:
 *  - open /dev/kdt_usage: the VFS calls try_module_get(fops->owner) in
 *    the open path and module_put() at the last close, so rmmod fails
 *    with EBUSY while a file is open;
 *  - write 1 to /sys/module/usage/parameters/pin: the handler calls
 *    try_module_get(THIS_MODULE) itself; writing 0 calls module_put().
 * Reading the device returns module_refcount(THIS_MODULE).
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>

static DEFINE_MUTEX(pin_lock);
static bool pinned;

static int pin_set(const char *val, const struct kernel_param *kp)
{
	bool want;
	int ret;

	ret = kstrtobool(val, &want);
	if (ret)
		return ret;
	guard(mutex)(&pin_lock);
	if (want == pinned)
		return 0;
	if (want) {
		if (!try_module_get(THIS_MODULE))
			return -ENODEV;	/* module is going away */
	} else {
		module_put(THIS_MODULE);
	}
	pinned = want;
	pr_info("pin=%d refcnt=%d\n", pinned, module_refcount(THIS_MODULE));
	return 0;
}

static const struct kernel_param_ops pin_ops = {
	.set = pin_set,
	.get = param_get_bool,
};
module_param_cb(pin, &pin_ops, &pinned, 0644);
MODULE_PARM_DESC(pin, "1 = take a module reference, 0 = drop it");

static ssize_t usage_read(struct file *file, char __user *buf, size_t len,
			  loff_t *ppos)
{
	char tmp[32];
	int n;

	n = scnprintf(tmp, sizeof(tmp), "refcnt=%d\n",
		      module_refcount(THIS_MODULE));
	return simple_read_from_buffer(buf, len, ppos, tmp, n);
}

static const struct file_operations usage_fops = {
	.owner = THIS_MODULE,	/* the VFS pins the module while open */
	.read = usage_read,
};

static struct miscdevice usage_dev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "kdt_usage",
	.fops = &usage_fops,
};

static int __init usage_init(void)
{
	int ret = misc_register(&usage_dev);

	if (ret)
		return ret;
	pr_info("loaded, refcnt=%d\n", module_refcount(THIS_MODULE));
	return 0;
}

static void __exit usage_exit(void)
{
	misc_deregister(&usage_dev);
	pr_info("unloaded\n");
}

module_init(usage_init);
module_exit(usage_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("Module reference counting demo");
