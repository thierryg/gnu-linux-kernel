// SPDX-License-Identifier: GPL-2.0
/*
 * cleanup_demo.c - error handling in kernel C, 2010 style and 2026 style.
 *
 * setup_goto()   : the classic goto ladder (Documentation/process/coding-style.rst
 *                  chapter 7, "Centralized exiting of functions").
 * setup_scoped() : the same logic with <linux/cleanup.h> (6.5+): __free(),
 *                  no_free_ptr(), guard(), scoped_guard(), return_ptr().
 * Both run with a failure injected at step 0 (none), 1, 2 and 3; the log
 * shows that both release exactly what was acquired, in reverse order.
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/cleanup.h>
#include <linux/err.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/spinlock.h>

struct res {
	char name[8];
};

static int fail_at;	/* step that fails, 0 = none */

static struct res *res_get(const char *name, int step)
{
	struct res *r;

	if (step == fail_at)
		return ERR_PTR(-ENOSPC);	/* injected failure */
	r = kzalloc_obj(struct res);	/* 7.0+: typed allocation */
	if (!r)
		return ERR_PTR(-ENOMEM);
	strscpy(r->name, name);
	pr_info("  get %s\n", name);
	return r;
}

static void res_put(struct res *r)
{
	pr_info("  put %s\n", r->name);
	kfree(r);
}

/* Teach __free() how to release a struct res *; tolerate NULL and ERR_PTR */
DEFINE_FREE(res_put, struct res *, if (!IS_ERR_OR_NULL(_T)) res_put(_T))

static DEFINE_MUTEX(ctx_lock);
static DEFINE_SPINLOCK(stats_lock);
static struct { struct res *a, *b, *c; } ctx;
static unsigned long setups;

static void ctx_release(void)
{
	res_put(ctx.c);
	res_put(ctx.b);
	res_put(ctx.a);
	ctx.a = NULL;
	ctx.b = NULL;
	ctx.c = NULL;
}

/* 2010 style: one label per acquired resource, unwound in reverse order */
static int setup_goto(void)
{
	struct res *a, *b, *c;
	int ret;

	mutex_lock(&ctx_lock);
	a = res_get("A", 1);
	if (IS_ERR(a)) {
		ret = PTR_ERR(a);
		goto out_unlock;
	}
	b = res_get("B", 2);
	if (IS_ERR(b)) {
		ret = PTR_ERR(b);
		goto out_put_a;
	}
	c = res_get("C", 3);
	if (IS_ERR(c)) {
		ret = PTR_ERR(c);
		goto out_put_b;
	}
	ctx.a = a;
	ctx.b = b;
	ctx.c = c;
	mutex_unlock(&ctx_lock);
	return 0;

out_put_b:
	res_put(b);
out_put_a:
	res_put(a);
out_unlock:
	mutex_unlock(&ctx_lock);
	return ret;
}

/* 2026 style: the compiler runs the cleanups when the variables die */
static int setup_scoped(void)
{
	guard(mutex)(&ctx_lock);	/* unlocked on every return below */

	struct res *a __free(res_put) = res_get("A", 1);
	if (IS_ERR(a))
		return PTR_ERR(a);
	struct res *b __free(res_put) = res_get("B", 2);
	if (IS_ERR(b))
		return PTR_ERR(b);
	struct res *c __free(res_put) = res_get("C", 3);
	if (IS_ERR(c))
		return PTR_ERR(c);

	/* success: transfer ownership, the cleanups now see NULL */
	ctx.a = no_free_ptr(a);
	ctx.b = no_free_ptr(b);
	ctx.c = no_free_ptr(c);

	scoped_guard(spinlock_irqsave, &stats_lock)
		setups++;
	return 0;
}

/* return_ptr(): hand a __free() object to the caller */
static struct res *make_named(const char *name)
{
	struct res *r __free(kfree) = kzalloc_obj(struct res);

	if (!r)
		return ERR_PTR(-ENOMEM);
	strscpy(r->name, name);
	return_ptr(r);
}

static int __init cleanup_demo_init(void)
{
	static const char * const names[] = { "goto", "scoped" };
	int (*const setup[])(void) = { setup_goto, setup_scoped };
	struct res *r;
	int i, ret;

	for (i = 0; i < ARRAY_SIZE(setup); i++) {
		for (fail_at = 0; fail_at <= 3; fail_at++) {
			pr_info("%s, failure at step %d:\n", names[i], fail_at);
			ret = setup[i]();
			if (ret) {
				pr_info("  -> %d (%pe)\n", ret, ERR_PTR(ret));
			} else {
				pr_info("  -> 0, releasing the context\n");
				guard(mutex)(&ctx_lock);
				ctx_release();
			}
		}
	}
	scoped_guard(spinlock_irqsave, &stats_lock)
		pr_info("successful scoped setups: %lu\n", setups);

	r = make_named("R");
	if (IS_ERR(r))
		return PTR_ERR(r);
	pr_info("make_named returned %s\n", r->name);
	kfree(r);
	return 0;
}

static void __exit cleanup_demo_exit(void)
{
}

module_init(cleanup_demo_init);
module_exit(cleanup_demo_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("goto unwinding vs scope-based cleanup");
