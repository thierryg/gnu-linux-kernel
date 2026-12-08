// SPDX-License-Identifier: GPL-2.0
/*
 * printk_demo.c - every printk flavor of a 7.3 kernel in one module:
 * the eight log levels, pr_fmt(), KERN_CONT, the _once and _ratelimited
 * variants, dev_*() on a real struct device, dev_err_probe() and the
 * most useful %p extensions (%pS, %pe, %*ph, %pI4, %pUb).
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/module.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/err.h>
#include <linux/printk.h>
#include <linux/uuid.h>

static const struct file_operations pd_fops = { .owner = THIS_MODULE };

static struct miscdevice pd_misc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "printk_demo",
	.fops = &pd_fops,
};

static int __init printk_demo_init(void)
{
	static const u8 mac[6] = { 0x02, 0x00, 0x5e, 0x10, 0x20, 0x30 };
	__be32 ip = htonl(0xc0a80001);	/* 192.168.0.1 */
	uuid_t uu;
	int i, ret;

	/* 1. the eight levels: one helper per level */
	pr_emerg("level 0 KERN_EMERG   (system is unusable)\n");
	pr_alert("level 1 KERN_ALERT   (action must be taken immediately)\n");
	pr_crit("level 2 KERN_CRIT    (critical conditions)\n");
	pr_err("level 3 KERN_ERR     (error conditions)\n");
	pr_warn("level 4 KERN_WARNING (warning conditions)\n");
	pr_notice("level 5 KERN_NOTICE  (normal but significant)\n");
	pr_info("level 6 KERN_INFO    (informational)\n");
	pr_debug("level 7 KERN_DEBUG   (compiled in, off until dynamic debug enables it)\n");
	/* raw printk() with an explicit level, as in 2.6 (no pr_fmt prefix) */
	printk(KERN_INFO "raw printk(KERN_INFO ...) still works\n");

	/* 2. continuation lines: KERN_CONT / pr_cont */
	pr_info("continuation:");
	for (i = 0; i < 4; i++)
		pr_cont(" %d", i);
	pr_cont("\n");

	/* 3. once and ratelimited: 20 calls, few messages */
	for (i = 0; i < 20; i++) {
		pr_info_once("pr_info_once: printed once although called 20 times\n");
		pr_warn_ratelimited("pr_warn_ratelimited: call %d\n", i);
	}

	/* 4. %p extensions (Documentation/core-api/printk-formats.rst) */
	pr_info("%%pS  symbol+offset: %pS\n", (void *)printk_demo_init);
	pr_info("%%ps  symbol only  : %ps\n", (void *)printk_demo_init);
	pr_info("%%pe  error pointer: %pe\n", ERR_PTR(-ENOMEM));
	pr_info("%%*ph hex buffer   : %*ph\n", (int)sizeof(mac), mac);
	pr_info("%%pM  MAC address  : %pM\n", mac);
	pr_info("%%pI4 IPv4 address : %pI4\n", &ip);
	uuid_gen(&uu);
	pr_info("%%pUb UUID         : %pUb\n", &uu);
	pr_info("%%p   hashed pointer: %p (%%px would leak the real address)\n", &uu);
	print_hex_dump(KERN_INFO, "printk_demo: hexdump: ", DUMP_PREFIX_OFFSET,
		       16, 1, "Hello, printk world!", 20, true);

	/* 5. device-relative messages: dev_*() prefixes driver and device name */
	ret = misc_register(&pd_misc);
	if (ret)
		return ret;
	dev_info(pd_misc.this_device, "dev_info on a misc device (minor %d)\n",
		 pd_misc.minor);
	dev_warn_once(pd_misc.this_device, "dev_warn_once\n");
	/* dev_err_probe(): -EPROBE_DEFER is logged at debug level only */
	ret = dev_err_probe(pd_misc.this_device, -EPROBE_DEFER, "clock not ready\n");
	dev_info(pd_misc.this_device, "dev_err_probe returned %pe\n", ERR_PTR(ret));
	ret = dev_err_probe(pd_misc.this_device, -EIO, "real failure\n");
	return 0;
}

static void __exit printk_demo_exit(void)
{
	misc_deregister(&pd_misc);
	pr_info("unloaded\n");
}

module_init(printk_demo_init);
module_exit(printk_demo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("printk levels, helpers and format extensions");
