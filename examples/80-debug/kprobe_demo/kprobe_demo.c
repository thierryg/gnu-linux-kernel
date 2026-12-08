// SPDX-License-Identifier: GPL-2.0
/*
 * kprobe_demo.c - a kprobe and a kretprobe on do_sys_openat2(), the common
 * path of open(2), openat(2) and openat2(2) (static in fs/open.c, so not
 * callable from a module, but probe-able: kprobes work on any kallsyms
 * address not on the kprobe blacklist).
 *
 *   insmod kprobe_demo.ko comm=cat     log the files that "cat" opens
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/module.h>
#include <linux/kprobes.h>
#include <linux/ptrace.h>
#include <linux/sched.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/atomic.h>

static char symbol[KSYM_NAME_LEN] = "do_sys_openat2";
module_param_string(symbol, symbol, sizeof(symbol), 0444);
static char comm[TASK_COMM_LEN] = "cat";
module_param_string(comm, comm, sizeof(comm), 0444);

static atomic_t hits = ATOMIC_INIT(0);

/* Runs before the probed instruction, with preemption disabled:
 * no sleeping, so only _nofault user copies are allowed here. */
static int open_pre(struct kprobe *p, struct pt_regs *regs)
{
	/* x86-64 ABI: arg0 di (dfd), arg1 si (filename), arg2 dx (how) */
	const char __user *ufn =
		(const char __user *)regs_get_kernel_argument(regs, 1);
	char fn[64];

	atomic_inc(&hits);
	if (strcmp(current->comm, comm))
		return 0;
	/* strncpy_from_user_nofault() is not exported to modules */
	if (copy_from_user_nofault(fn, ufn, sizeof(fn) - 1))
		strscpy(fn, "?", sizeof(fn));
	fn[sizeof(fn) - 1] = '\0';
	pr_info("pre : %s[%d] %s(dfd=%d, \"%s\") ip=%pS\n", current->comm,
		current->pid, p->symbol_name,
		(int)regs_get_kernel_argument(regs, 0), fn,
		(void *)instruction_pointer(regs));
	return 0;
}

static struct kprobe kp = {
	.pre_handler = open_pre,
};

/* kretprobe: runs when the probed function returns */
static int open_ret(struct kretprobe_instance *ri, struct pt_regs *regs)
{
	if (!strcmp(current->comm, comm))
		pr_info("ret : %s[%d] returned %ld\n", current->comm,
			current->pid, (long)regs_return_value(regs));
	return 0;
}

static struct kretprobe krp = {
	.handler = open_ret,
	.maxactive = 16,	/* instances that can be in flight at once */
};

static int __init kprobe_demo_init(void)
{
	int ret;

	kp.symbol_name = symbol;
	ret = register_kprobe(&kp);
	if (ret < 0) {
		pr_err("register_kprobe(%s): %pe\n", symbol, ERR_PTR(ret));
		return ret;
	}
	krp.kp.symbol_name = symbol;
	ret = register_kretprobe(&krp);
	if (ret < 0) {
		unregister_kprobe(&kp);
		pr_err("register_kretprobe(%s): %pe\n", symbol, ERR_PTR(ret));
		return ret;
	}
	pr_info("kprobe at %pS (%px), tracing comm=%s\n", kp.addr, kp.addr, comm);
	return 0;
}

static void __exit kprobe_demo_exit(void)
{
	unregister_kretprobe(&krp);
	unregister_kprobe(&kp);
	pr_info("removed: %d hits, kprobe missed %lu, kretprobe missed %d\n",
		atomic_read(&hits), kp.nmissed, krp.nmissed);
}

module_init(kprobe_demo_init);
module_exit(kprobe_demo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("kprobe + kretprobe on do_sys_openat2");
