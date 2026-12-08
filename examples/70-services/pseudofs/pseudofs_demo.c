// SPDX-License-Identifier: GPL-2.0
/*
 * pseudofs_demo.c - the KDT2010 /proc/perso example (slides 374-375) ported
 * to proc_ops (5.6), plus the right place for each kind of data in 2026:
 *
 *   /proc/perso                   slide example: read counts, write sets
 *   /proc/svc_demo/stats          proc_create_single(): one show() function
 *   /proc/svc_demo/items          proc_create_seq(): seq_file iterator
 *   /sys/kernel/svc_demo/         kobject + attribute group (one value/file)
 *   /sys/kernel/debug/svc_demo/   debugfs: u32, bool, atomic_t, custom files
 */
#include <linux/module.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/uaccess.h>
#include <linux/kobject.h>
#include <linux/sysfs.h>
#include <linux/debugfs.h>
#include <linux/atomic.h>
#include <linux/mutex.h>
#include <linux/jiffies.h>

/* ---- 1. /proc/perso: the slide example -------------------------------- */
static int perso_counter;
static DEFINE_MUTEX(perso_lock);

static ssize_t perso_read(struct file *file, char __user *ubuf, size_t len,
			  loff_t *ppos)
{
	char line[80];
	int n;

	if (*ppos > 0)
		return 0;		/* one record per open: EOF afterwards */
	scoped_guard(mutex, &perso_lock)
		n = scnprintf(line, sizeof(line),
			      "You have read /proc/perso %d times\n",
			      ++perso_counter);
	return simple_read_from_buffer(ubuf, len, ppos, line, n);
}

static ssize_t perso_write(struct file *file, const char __user *ubuf,
			   size_t len, loff_t *ppos)
{
	int n, ret;

	/* copies, NUL-terminates, parses and range-checks in one call */
	ret = kstrtoint_from_user(ubuf, len, 10, &n);
	if (ret)
		return ret;
	scoped_guard(mutex, &perso_lock)
		perso_counter = n;
	pr_info("pseudofs: value %d written to /proc/perso\n", n);
	return len;
}

static const struct proc_ops perso_ops = {
	.proc_read = perso_read,
	.proc_write = perso_write,
	.proc_lseek = default_llseek,
};

/* ---- 2. /proc/svc_demo/stats and /items ------------------------------- */
static struct proc_dir_entry *proc_dir;
static atomic_t events = ATOMIC_INIT(0);
static const char * const items[] = { "alpha", "beta", "gamma", "delta" };

static int stats_show(struct seq_file *m, void *v)
{
	seq_printf(m, "events: %d\nuptime_jiffies: %lu\nperso: %d\n",
		   atomic_read(&events), jiffies - INITIAL_JIFFIES,
		   READ_ONCE(perso_counter));
	return 0;
}

static void *items_start(struct seq_file *m, loff_t *pos)
{
	return *pos < ARRAY_SIZE(items) ? (void *)&items[*pos] : NULL;
}

static void *items_next(struct seq_file *m, void *v, loff_t *pos)
{
	++*pos;
	return items_start(m, pos);
}

static void items_stop(struct seq_file *m, void *v)
{
}

static int items_show(struct seq_file *m, void *v)
{
	const char * const *p = v;

	seq_printf(m, "%td %s\n", p - items, *p);
	return 0;
}

static const struct seq_operations items_seq_ops = {
	.start = items_start,
	.next = items_next,
	.stop = items_stop,
	.show = items_show,
};

/* ---- 3. sysfs: /sys/kernel/svc_demo/{threshold,events,reset} ---------- */
static struct kobject *svc_kobj;
static unsigned int threshold = 10;

static ssize_t threshold_show(struct kobject *kobj, struct kobj_attribute *attr,
			      char *buf)
{
	return sysfs_emit(buf, "%u\n", threshold);	/* one value per file */
}

static ssize_t threshold_store(struct kobject *kobj, struct kobj_attribute *attr,
			       const char *buf, size_t count)
{
	int ret = kstrtouint(buf, 0, &threshold);

	return ret ? ret : count;
}

static ssize_t events_show(struct kobject *kobj, struct kobj_attribute *attr,
			   char *buf)
{
	return sysfs_emit(buf, "%d\n", atomic_read(&events));
}

static ssize_t reset_store(struct kobject *kobj, struct kobj_attribute *attr,
			   const char *buf, size_t count)
{
	atomic_set(&events, 0);
	sysfs_notify(kobj, NULL, "events");	/* wakes poll() on "events" */
	return count;
}

static struct kobj_attribute threshold_attr = __ATTR_RW(threshold);
static struct kobj_attribute events_attr = __ATTR_RO(events);
static struct kobj_attribute reset_attr = __ATTR_WO(reset);

static struct attribute *svc_attrs[] = {
	&threshold_attr.attr,
	&events_attr.attr,
	&reset_attr.attr,
	NULL,
};

static const struct attribute_group svc_group = {
	.attrs = svc_attrs,
};

/* ---- 4. debugfs: /sys/kernel/debug/svc_demo/ -------------------------- */
static struct dentry *dbg_dir;
static u32 dbg_level = 3;
static bool dbg_verbose;

static int trigger_set(void *data, u64 val)
{
	atomic_add(val, &events);
	return 0;
}
DEFINE_DEBUGFS_ATTRIBUTE(trigger_fops, NULL, trigger_set, "%llu\n");

static int state_show(struct seq_file *m, void *unused)
{
	seq_printf(m, "level=%u verbose=%d threshold=%u events=%d\n", dbg_level,
		   dbg_verbose, threshold, atomic_read(&events));
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(state);		/* defines state_fops */

static int __init pseudofs_init(void)
{
	int ret;

	if (!proc_create("perso", 0644, NULL, &perso_ops))
		return -ENOMEM;
	proc_dir = proc_mkdir("svc_demo", NULL);
	if (!proc_dir ||
	    !proc_create_single("stats", 0444, proc_dir, stats_show) ||
	    !proc_create_seq("items", 0444, proc_dir, &items_seq_ops)) {
		ret = -ENOMEM;
		goto err_proc;
	}

	svc_kobj = kobject_create_and_add("svc_demo", kernel_kobj);
	if (!svc_kobj) {
		ret = -ENOMEM;
		goto err_proc;
	}
	ret = sysfs_create_group(svc_kobj, &svc_group);
	if (ret)
		goto err_kobj;

	/* debugfs calls return no error to check (5.x): failures are silent */
	dbg_dir = debugfs_create_dir("svc_demo", NULL);
	debugfs_create_u32("level", 0644, dbg_dir, &dbg_level);
	debugfs_create_bool("verbose", 0644, dbg_dir, &dbg_verbose);
	debugfs_create_atomic_t("events", 0444, dbg_dir, &events);
	debugfs_create_file_unsafe("trigger", 0200, dbg_dir, NULL, &trigger_fops);
	debugfs_create_file("state", 0444, dbg_dir, NULL, &state_fops);
	return 0;

err_kobj:
	kobject_put(svc_kobj);
err_proc:
	remove_proc_subtree("svc_demo", NULL);
	remove_proc_entry("perso", NULL);
	return ret;
}

static void __exit pseudofs_exit(void)
{
	debugfs_remove(dbg_dir);		/* recursive since 5.x */
	sysfs_remove_group(svc_kobj, &svc_group);
	kobject_put(svc_kobj);
	remove_proc_subtree("svc_demo", NULL);
	remove_proc_entry("perso", NULL);
}

module_init(pseudofs_init);
module_exit(pseudofs_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("procfs (proc_ops, seq_file), sysfs attributes and debugfs");
