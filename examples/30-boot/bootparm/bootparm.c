// SPDX-License-Identifier: GPL-2.0
/*
 * bootparm.c - module parameters, and where their values come from.
 *
 * The same module_param() declarations give:
 *   - "insmod bootparm.ko level=3"        (arguments of init_module(2)),
 *   - "modprobe bootparm"                 (options from the /etc/modprobe.d files
 *                                          and "bootparm.xxx=" words of
 *                                          /proc/cmdline, added by kmod),
 *   - "bootparm.level=3" on the kernel command line, applied by the kernel
 *     itself (parse_args() in start_kernel()) only if the code is built in,
 *   - /sys/module/bootparm/parameters/<name>, with the given permissions.
 */
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/kernel.h>
#include <linux/string.h>

static int level = 1;
module_param(level, int, 0644);
MODULE_PARM_DESC(level, "verbosity level, 0-9 (default 1)");

static char *name = "none";
module_param(name, charp, 0444);
MODULE_PARM_DESC(name, "a name (charp: the kernel keeps a copy)");

static int ports[4];
static int nports;
module_param_array(ports, int, &nports, 0444);
MODULE_PARM_DESC(ports, "up to 4 port numbers, comma separated");

static bool enable = true;
module_param(enable, bool, 0644);
MODULE_PARM_DESC(enable, "bool: y/n/1/0/Y/N, or just \"enable\"");

/* a parameter with its own parser: only "fast" or "safe" are accepted */
static char mode[8] = "safe";

static int mode_set(const char *val, const struct kernel_param *kp)
{
	char buf[8];

	strscpy(buf, val, sizeof(buf));
	strim(buf);
	if (strcmp(buf, "fast") && strcmp(buf, "safe"))
		return -EINVAL;
	strscpy(mode, buf, sizeof(mode));
	pr_info("bootparm: mode set to %s\n", mode);
	return 0;
}

static int mode_get(char *buffer, const struct kernel_param *kp)
{
	return sysfs_emit(buffer, "%s\n", mode);
}

static const struct kernel_param_ops mode_ops = {
	.set = mode_set,
	.get = mode_get,
};
module_param_cb(mode, &mode_ops, NULL, 0644);
MODULE_PARM_DESC(mode, "\"fast\" or \"safe\" (validated by a callback)");

static int __init bootparm_init(void)
{
	int i;

	pr_info("bootparm: level=%d name=%s enable=%d mode=%s nports=%d\n",
		level, name, enable, mode, nports);
	for (i = 0; i < nports; i++)
		pr_info("bootparm: ports[%d]=%d\n", i, ports[i]);
	return 0;
}

static void __exit bootparm_exit(void)
{
	pr_info("bootparm: unloaded (level was %d)\n", level);
}

module_init(bootparm_init);
module_exit(bootparm_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("Module parameters from insmod, modprobe.d and the kernel command line");
