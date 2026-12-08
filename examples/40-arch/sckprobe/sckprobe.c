// SPDX-License-Identifier: GPL-2.0
/*
 * sckprobe.c - observe a system call without touching the syscall table
 * (Part IV, "syscall hooking" in 2026).
 *
 * A kprobe on do_sys_openat2() (the common path of open, openat, openat2,
 * creat) logs the file name of every open made by processes named @comm;
 * a kretprobe on the same function logs the returned fd or error.
 * Supported, safe, and removable: the 2.6-era technique of patching
 * sys_call_table is impossible on 7.3 (see the document).
 */
#include <linux/module.h>
#include <linux/kprobes.h>
#include <linux/ptrace.h>
#include <linux/sched.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/atomic.h>

static char comm[TASK_COMM_LEN] = "cat";
module_param_string(comm, comm, sizeof(comm), 0644);
MODULE_PARM_DESC(comm, "only report processes with this name");

static atomic_t hits = ATOMIC_INIT(0);

static bool interesting(void)
{
	return !strcmp(current->comm, comm);
}

/*
 * strncpy_from_user_nofault() is not exported to modules; copy byte by
 * byte with copy_from_user_nofault() (we run with preemption disabled,
 * so we must not sleep on a page fault: the _nofault variant fails instead).
 */
static void fetch_user_string(char *dst, const char __user *src, size_t size)
{
	size_t i;

	for (i = 0; i < size - 1; i++) {
		if (copy_from_user_nofault(&dst[i], src + i, 1)) {
			strscpy(dst, "?", size);
			return;
		}
		if (!dst[i])
			return;
	}
	dst[i] = 0;
}

/* int do_sys_openat2(int dfd, const char __user *filename, struct open_how *how) */
static int open_pre(struct kprobe *p, struct pt_regs *regs)
{
	const char __user *uname;
	char name[64];

	atomic_inc(&hits);
	if (!interesting())
		return 0;
	uname = (const char __user *)regs_get_kernel_argument(regs, 1);
	fetch_user_string(name, uname, sizeof(name));
	pr_info("sckprobe: %s[%d] open(\"%s\") dfd=%d\n", current->comm,
		current->pid, name, (int)regs_get_kernel_argument(regs, 0));
	return 0;
}

static struct kprobe kp = {
	.symbol_name	= "do_sys_openat2",
	.pre_handler	= open_pre,
};

static int open_ret(struct kretprobe_instance *ri, struct pt_regs *regs)
{
	int ret = (int)regs_return_value(regs);	/* int in 7.3 */

	if (interesting())
		pr_info("sckprobe: %s[%d] open returned %d\n", current->comm,
			current->pid, ret);
	return 0;
}

static struct kretprobe krp = {
	.kp.symbol_name	= "do_sys_openat2",
	.handler	= open_ret,
	.maxactive	= 16,
};

static int __init sckprobe_init(void)
{
	int ret = register_kprobe(&kp);

	if (ret) {
		pr_err("sckprobe: register_kprobe: %d\n", ret);
		return ret;
	}
	ret = register_kretprobe(&krp);
	if (ret) {
		unregister_kprobe(&kp);
		return ret;
	}
	pr_info("sckprobe: kprobe at %pS (%px), filtering comm=%s\n", kp.addr,
		kp.addr, comm);
	return 0;
}

static void __exit sckprobe_exit(void)
{
	unregister_kretprobe(&krp);
	unregister_kprobe(&kp);
	pr_info("sckprobe: %d calls of do_sys_openat2 seen, %d kretprobe misses\n",
		atomic_read(&hits), krp.nmissed);
}

module_init(sckprobe_init);
module_exit(sckprobe_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("Trace open() with a kprobe and a kretprobe");
