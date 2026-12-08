// SPDX-License-Identifier: GPL-2.0
/*
 * ftrace_ops_demo.c - use ftrace from a module: register a struct ftrace_ops
 * whose callback runs at the entry of the filtered functions (the same
 * mechanism used by the function tracer, kprobes-on-ftrace, livepatch and
 * BPF trampolines). Counts calls to vfs_read() and vfs_write() and the
 * bytes requested, readable in /sys/kernel/debug/ftrace_ops_demo.
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/module.h>
#include <linux/ftrace.h>
#include <linux/debugfs.h>
#include <linux/seq_file.h>
#include <linux/atomic.h>

static atomic64_t calls[2], bytes[2];
static struct dentry *dfile;

/* Called with preemption disabled at the fentry of every filtered
 * function. FTRACE_OPS_FL_RECURSION is not set, so the core already
 * protects us against recursion; ftrace_regs gives the arguments. */
static void notrace count(int i, struct ftrace_regs *fregs)
{
	atomic64_inc(&calls[i]);
	/* vfs_read/vfs_write(file, buf, count, pos): count is argument 2 */
	atomic64_add(ftrace_regs_get_argument(fregs, 2), &bytes[i]);
}

static void notrace read_cb(unsigned long ip, unsigned long parent_ip,
			    struct ftrace_ops *op, struct ftrace_regs *fregs)
{
	count(0, fregs);
}

static void notrace write_cb(unsigned long ip, unsigned long parent_ip,
			     struct ftrace_ops *op, struct ftrace_regs *fregs)
{
	count(1, fregs);
}

/* one ftrace_ops per function: vfs_read and ftrace_location() are not
 * exported, so the callback cannot compare ip with &vfs_read */
static struct ftrace_ops read_ops = { .func = read_cb };
static struct ftrace_ops write_ops = { .func = write_cb };

static int stats_show(struct seq_file *m, void *v)
{
	seq_printf(m, "vfs_read : %lld calls, %lld bytes requested\n",
		   atomic64_read(&calls[0]), atomic64_read(&bytes[0]));
	seq_printf(m, "vfs_write: %lld calls, %lld bytes requested\n",
		   atomic64_read(&calls[1]), atomic64_read(&bytes[1]));
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(stats);

static int __init ftrace_ops_demo_init(void)
{
	static unsigned char rd[] = "vfs_read", wr[] = "vfs_write";
	int ret;

	/* the filter takes the same syntax as set_ftrace_filter */
	ret = ftrace_set_filter(&read_ops, rd, sizeof(rd) - 1, 1);
	if (!ret)
		ret = ftrace_set_filter(&write_ops, wr, sizeof(wr) - 1, 1);
	if (!ret)
		ret = register_ftrace_function(&read_ops);
	if (ret)
		goto free;
	ret = register_ftrace_function(&write_ops);
	if (ret) {
		unregister_ftrace_function(&read_ops);
		goto free;
	}
	dfile = debugfs_create_file("ftrace_ops_demo", 0444, NULL, NULL,
				    &stats_fops);
	pr_info("hooked vfs_read and vfs_write\n");
	return 0;
free:
	ftrace_free_filter(&read_ops);
	ftrace_free_filter(&write_ops);
	return ret;
}

static void __exit ftrace_ops_demo_exit(void)
{
	debugfs_remove(dfile);
	unregister_ftrace_function(&write_ops);
	unregister_ftrace_function(&read_ops);
	ftrace_free_filter(&write_ops);
	ftrace_free_filter(&read_ops);
}

module_init(ftrace_ops_demo_init);
module_exit(ftrace_ops_demo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("count vfs_read/vfs_write calls with a struct ftrace_ops");
