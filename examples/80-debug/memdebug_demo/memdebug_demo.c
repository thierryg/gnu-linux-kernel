// SPDX-License-Identifier: GPL-2.0
/*
 * memdebug_demo.c - deliberate memory bugs for the kernel's memory
 * debugging tools. Commands written to /sys/kernel/debug/memdebug_demo/cmd:
 *
 *   leak N       N x kmalloc(200), pointers dropped        kmemleak, allocinfo
 *   keep N       N objects from our own cache, kept         slabinfo, alloc_calls
 *   cacheleak N  N objects from our cache, dropped          kmem_cache_destroy
 *   hidden       pointer stored XOR-ed: a false positive    kmemleak
 *   notleak      same, annotated with kmemleak_not_leak()   kmemleak
 *   pages N      N order-0 pages, never freed               page_owner
 *   redzone      kmalloc(24), write byte 24                 slub_debug=Z
 *   poison       kmalloc(64), free, write after free        slub_debug=P
 *   refcount     refcount_t underflow and inc-from-zero     refcount_t WARN
 *   odebug       kfree() of a struct with an armed timer    DEBUG_OBJECTS
 *   alloc N      N kmalloc()s with correct error unwinding  fault injection
 *   pageuaf      read a freed page                          debug_pagealloc
 *   free         free the "keep" objects
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/module.h>
#include <linux/debugfs.h>
#include <linux/fs.h>
#include <linux/slab.h>
#include <linux/gfp.h>
#include <linux/mm.h>
#include <linux/list.h>
#include <linux/mutex.h>
#include <linux/kmemleak.h>
#include <linux/refcount.h>
#include <linux/timer.h>
#include <linux/uaccess.h>

struct md_obj {			/* 192 bytes: its own cache, never merged */
	struct list_head node;
	u32 seq;
	char payload[172];
};

struct md_timer_holder {
	struct timer_list timer;
	int armed;
};

static struct kmem_cache *md_cache;
static LIST_HEAD(kept);
static DEFINE_MUTEX(md_lock);
static unsigned long hidden_ptr;	/* XOR-ed: kmemleak cannot see it */
static struct dentry *dir;
static volatile int off;		/* defeats compile-time bound checks */

static noinline void md_leak_kmalloc(int n)
{
	int i;

	for (i = 0; i < n; i++) {
		char *p = kmalloc(200, GFP_KERNEL);

		if (p)
			snprintf(p, 200, "leaked object %d", i);
		/* p goes out of scope: nobody can free it any more */
	}
	pr_info("leaked %d x kmalloc(200)\n", n);
}

static noinline int md_keep(int n, bool drop)
{
	int i;

	for (i = 0; i < n; i++) {
		struct md_obj *o = kmem_cache_alloc(md_cache, GFP_KERNEL);

		if (!o)
			return -ENOMEM;
		o->seq = i;
		if (drop)
			continue;	/* leaked from our own cache */
		mutex_lock(&md_lock);
		list_add(&o->node, &kept);
		mutex_unlock(&md_lock);
	}
	pr_info("%s %d objects from cache memdebug_obj\n",
		drop ? "leaked" : "kept", n);
	return 0;
}

static void md_free_kept(void)
{
	struct md_obj *o, *t;
	int n = 0;

	mutex_lock(&md_lock);
	list_for_each_entry_safe(o, t, &kept, node) {
		list_del(&o->node);
		kmem_cache_free(md_cache, o);
		n++;
	}
	mutex_unlock(&md_lock);
	pr_info("freed %d kept objects\n", n);
}

static noinline void md_hidden(bool annotate)
{
	void *p = kmalloc(128, GFP_KERNEL);

	if (!p)
		return;
	if (annotate)
		kmemleak_not_leak(p);	/* "I know: do not report it" */
	if (hidden_ptr)		/* free the previous one, if any */
		kfree((void *)(hidden_ptr ^ 0x5a5a5a5aUL));
	hidden_ptr = (unsigned long)p ^ 0x5a5a5a5aUL;
	pr_info("pointer stored XOR-ed (%s)\n", annotate ? "annotated" : "not annotated");
}

static noinline void md_pages(int n)
{
	int i;

	for (i = 0; i < n; i++)
		if (!alloc_page(GFP_KERNEL))
			break;
	pr_info("leaked %d pages\n", i);
}

static noinline void md_redzone(void)
{
	char *p = kmalloc(24, GFP_KERNEL);	/* served from kmalloc-32 */

	if (!p)
		return;
	p[24 + off] = 0x42;	/* inside the slot, past the requested size */
	pr_info("wrote p[24] of a 24-byte object, freeing it\n");
	kfree(p);		/* slub_debug checks the red zone here */
}

static noinline void md_poison(void)
{
	char *p = kmalloc(64, GFP_KERNEL);

	if (!p)
		return;
	kfree(p);
	p[8 + off] = 0x42;	/* use after free: overwrites the 0x6b poison */
	pr_info("wrote into a freed 64-byte object\n");
	/* detected when the object is allocated again, or by validate */
}

static noinline void md_refcount(void)
{
	refcount_t r = REFCOUNT_INIT(1);

	if (refcount_dec_and_test(&r))
		pr_info("last reference dropped\n");
	refcount_dec(&r);	/* underflow: WARN, counter saturates */
	pr_info("refcount now %u (saturated, the object is leaked not freed)\n",
		refcount_read(&r));
	r = (refcount_t)REFCOUNT_INIT(0);
	refcount_inc(&r);	/* increment on 0: use-after-free WARN */
}

static void md_timer_fn(struct timer_list *t)
{
	pr_info("timer fired\n");
}

static noinline void md_odebug(void)
{
	struct md_timer_holder *h = kzalloc(sizeof(*h), GFP_KERNEL);

	if (!h)
		return;
	timer_setup(&h->timer, md_timer_fn, 0);
	mod_timer(&h->timer, jiffies + 3600 * HZ);
	h->armed = 1;
	/* BUG: missing timer_delete_sync(&h->timer). DEBUG_OBJECTS_FREE
	 * catches it, and its fixup deactivates the timer before the free. */
	kfree(h);
}

static noinline int md_alloc(int n)
{
	void **v;
	int i, ret = 0;

	v = kcalloc(n, sizeof(*v), GFP_KERNEL);
	if (!v)
		return -ENOMEM;
	for (i = 0; i < n; i++) {
		v[i] = kmalloc(512, GFP_KERNEL);
		if (!v[i]) {
			pr_info("allocation %d/%d failed: unwinding\n", i + 1, n);
			ret = -ENOMEM;
			break;
		}
	}
	while (--i >= 0)
		kfree(v[i]);
	kfree(v);
	if (!ret)
		pr_info("%d allocations succeeded\n", n);
	return ret;
}

static noinline void md_pageuaf(void)
{
	struct page *pg = alloc_page(GFP_KERNEL);
	volatile char *va;

	if (!pg)
		return;
	va = page_address(pg);
	va[0] = 1;
	__free_page(pg);
	pr_info("reading a freed page at %px\n", va);
	pr_info("read %d\n", va[0]);	/* unmapped with debug_pagealloc=on */
}

static ssize_t cmd_write(struct file *f, const char __user *ubuf,
			 size_t len, loff_t *ppos)
{
	char buf[32], cmd[16];
	int n = 1, ret = 0;

	if (len >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, len))
		return -EFAULT;
	buf[len] = '\0';
	if (sscanf(buf, "%15s %d", cmd, &n) < 1 || n < 1 || n > 100000)
		return -EINVAL;

	if (!strcmp(cmd, "leak"))
		md_leak_kmalloc(n);
	else if (!strcmp(cmd, "keep"))
		ret = md_keep(n, false);
	else if (!strcmp(cmd, "cacheleak"))
		ret = md_keep(n, true);
	else if (!strcmp(cmd, "free"))
		md_free_kept();
	else if (!strcmp(cmd, "hidden"))
		md_hidden(false);
	else if (!strcmp(cmd, "notleak"))
		md_hidden(true);
	else if (!strcmp(cmd, "pages"))
		md_pages(n);
	else if (!strcmp(cmd, "redzone"))
		md_redzone();
	else if (!strcmp(cmd, "poison"))
		md_poison();
	else if (!strcmp(cmd, "refcount"))
		md_refcount();
	else if (!strcmp(cmd, "odebug"))
		md_odebug();
	else if (!strcmp(cmd, "alloc"))
		ret = md_alloc(n);
	else if (!strcmp(cmd, "pageuaf"))
		md_pageuaf();
	else
		return -EINVAL;
	return ret ? ret : len;
}

static const struct file_operations cmd_fops = {
	.owner = THIS_MODULE,
	.write = cmd_write,
};

static int __init memdebug_demo_init(void)
{
	md_cache = kmem_cache_create("memdebug_obj", sizeof(struct md_obj), NULL,
				     SLAB_NO_MERGE);
	if (!md_cache)
		return -ENOMEM;
	dir = debugfs_create_dir("memdebug_demo", NULL);
	debugfs_create_file_unsafe("cmd", 0200, dir, NULL, &cmd_fops);
	return 0;
}

static void __exit memdebug_demo_exit(void)
{
	debugfs_remove(dir);
	md_free_kept();
	if (hidden_ptr)
		kfree((void *)(hidden_ptr ^ 0x5a5a5a5aUL));
	kmem_cache_destroy(md_cache);	/* complains if objects remain */
}

module_init(memdebug_demo_init);
module_exit(memdebug_demo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("deliberate kernel memory bugs for kmemleak, slub_debug & co");
