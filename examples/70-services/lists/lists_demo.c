// SPDX-License-Identifier: GPL-2.0
/*
 * lists_demo.c - the KDT2010 slide 313-314 list example, then the rest of the
 * kernel's generic containers: safe deletion while iterating, splice, sort,
 * hlist hash tables, lock-less llist, XArray and rbtree.
 */
#include <linux/module.h>
#include <linux/list.h>
#include <linux/list_sort.h>
#include <linux/hashtable.h>
#include <linux/llist.h>
#include <linux/xarray.h>
#include <linux/rbtree.h>
#include <linux/slab.h>

/* ---- 1. slides 313-314, unchanged API, modern iteration ---------------- */
struct mystruct {
	int data;
	struct list_head mylist;
};

static LIST_HEAD(mylinkedlist);

static void slide_example(void)
{
	static struct mystruct first = {
		.data = 10,
		.mylist = LIST_HEAD_INIT(first.mylist),
	};
	static struct mystruct second;
	struct mystruct *datastructureptr;
	struct list_head *position;

	second.data = 20;
	INIT_LIST_HEAD(&second.mylist);

	list_add(&first.mylist, &mylinkedlist);		/* at the head */
	list_add(&second.mylist, &mylinkedlist);	/* at the head again */

	list_for_each(position, &mylinkedlist) {
		datastructureptr = list_entry(position, struct mystruct, mylist);
		pr_info("lists: list_for_each: data = %d\n", datastructureptr->data);
	}
	list_for_each_entry(datastructureptr, &mylinkedlist, mylist)
		pr_info("lists: list_for_each_entry: data = %d\n",
			datastructureptr->data);
	list_del(&first.mylist);
	list_del(&second.mylist);
}

/* ---- 2. dynamic elements: add_tail, safe delete, splice, sort, move ---- */
struct item {
	int key;
	struct list_head node;
};

static int item_cmp(void *priv, const struct list_head *a,
		    const struct list_head *b)
{
	return list_entry(a, struct item, node)->key -
	       list_entry(b, struct item, node)->key;
}

static void print_list(const char *what, struct list_head *head)
{
	char buf[96];
	struct item *it;
	int len = 0;

	buf[0] = '\0';
	list_for_each_entry(it, head, node)
		len += scnprintf(buf + len, sizeof(buf) - len, " %d", it->key);
	pr_info("lists: %-22s [%s ] (%zu nodes)\n", what, buf,
		list_count_nodes(head));
}

static void dynamic_lists(void)
{
	static const int keys[] = { 42, 7, 19, 3, 88, 21 };
	LIST_HEAD(a);
	LIST_HEAD(b);
	struct item *it, *tmp;
	int i;

	for (i = 0; i < ARRAY_SIZE(keys); i++) {
		it = kmalloc(sizeof(*it), GFP_KERNEL);
		if (!it)
			break;
		it->key = keys[i];
		list_add_tail(&it->node, i < 3 ? &a : &b);
	}
	print_list("a", &a);
	print_list("b", &b);
	list_splice_tail_init(&b, &a);		/* b is empty afterwards */
	print_list("a after splice", &a);
	list_sort(NULL, &a, item_cmp);		/* stable merge sort */
	print_list("a after list_sort", &a);

	/* deleting while iterating needs the _safe variant */
	list_for_each_entry_safe(it, tmp, &a, node)
		if (it->key % 2) {
			list_del(&it->node);
			kfree(it);
		}
	print_list("odd keys removed", &a);
	it = list_first_entry_or_null(&a, struct item, node);
	if (it)
		list_move_tail(&it->node, &a);	/* rotate the first one */
	print_list("after list_move_tail", &a);
	list_for_each_entry_safe(it, tmp, &a, node) {
		list_del(&it->node);
		kfree(it);
	}
	pr_info("lists: list_empty(a)=%d\n", list_empty(&a));
}

/* ---- 3. hlist: hash table buckets with a one-pointer head --------------- */
struct account {
	int uid;
	const char *name;
	struct hlist_node hnode;
};

static void hash_tables(void)
{
	DEFINE_HASHTABLE(users, 3);		/* 8 buckets of hlist_head */
	static struct account u[] = {
		{ 0, "root" }, { 1000, "alice" }, { 1001, "bob" }, { 1008, "carol" },
	};
	struct account *p;
	int i, bkt, n = 0;

	hash_init(users);
	for (i = 0; i < ARRAY_SIZE(u); i++)
		hash_add(users, &u[i].hnode, u[i].uid);
	hash_for_each_possible(users, p, hnode, 1001)
		if (p->uid == 1001)
			pr_info("lists: hash lookup uid 1001 -> %s\n", p->name);
	hash_for_each(users, bkt, p, hnode)
		n++;
	pr_info("lists: hash table: %d entries in %d buckets, "
		"sizeof(hlist_head)=%zu, sizeof(list_head)=%zu\n",
		n, (int)HASH_SIZE(users), sizeof(struct hlist_head),
		sizeof(struct list_head));
	for (i = 0; i < ARRAY_SIZE(u); i++)
		hash_del(&u[i].hnode);
}

/* ---- 4. llist: lock-less push from any context, batch pop -------------- */
struct event {
	int id;
	struct llist_node lnode;
};

static void lockless_list(void)
{
	static struct event ev[4];
	LLIST_HEAD(pending);
	struct llist_node *batch;
	struct event *e;
	int i;

	for (i = 0; i < ARRAY_SIZE(ev); i++) {
		ev[i].id = i;
		llist_add(&ev[i].lnode, &pending);	/* cmpxchg, NMI-safe */
	}
	batch = llist_del_all(&pending);		/* LIFO order */
	batch = llist_reverse_order(batch);		/* back to FIFO */
	llist_for_each_entry(e, batch, lnode)
		pr_info("lists: llist event %d\n", e->id);
}

/* ---- 5. XArray: an auto-resizing array of pointers indexed by long ----- */
static DEFINE_XARRAY_ALLOC(xa);	/* static: its spinlock needs a static key */

static void xarray_demo(void)
{
	static const char * const names[] = { "eth0", "eth1", "wlan0" };
	unsigned long index;
	u32 id;
	void *entry;
	int i;

	for (i = 0; i < ARRAY_SIZE(names); i++)
		if (!xa_alloc(&xa, &id, (void *)names[i], xa_limit_31b, GFP_KERNEL))
			pr_info("lists: xa_alloc -> id %u for %s\n", id, names[i]);
	xa_store(&xa, 1000000, (void *)"sparse", GFP_KERNEL);	/* sparse is cheap */
	xa_for_each(&xa, index, entry)
		pr_info("lists: xa[%lu] = %s\n", index, (const char *)entry);
	pr_info("lists: xa_load(2) = %s\n", (const char *)xa_load(&xa, 2));
	xa_destroy(&xa);
}

/* ---- 6. rbtree: ordered map with O(log n) insert/lookup ---------------- */
struct extent {
	u64 start;
	struct rb_node rb;
};

static bool range_less(struct rb_node *a, const struct rb_node *b)
{
	return rb_entry(a, struct extent, rb)->start <
	       rb_entry(b, struct extent, rb)->start;
}

static int range_cmp(const void *key, const struct rb_node *n)
{
	u64 k = *(const u64 *)key, s = rb_entry(n, struct extent, rb)->start;

	return k < s ? -1 : k > s;
}

static void rbtree_demo(void)
{
	static struct extent r[] = { { 500 }, { 100 }, { 900 }, { 300 } };
	struct rb_root_cached root = RB_ROOT_CACHED;
	struct rb_node *n;
	u64 key = 300;
	int i;

	for (i = 0; i < ARRAY_SIZE(r); i++)
		rb_add_cached(&r[i].rb, &root, range_less);
	pr_info("lists: rbtree leftmost (cached) = %llu\n",
		rb_entry(rb_first_cached(&root), struct extent, rb)->start);
	for (n = rb_first_cached(&root); n; n = rb_next(n))
		pr_info("lists: rbtree in order: %llu\n",
			rb_entry(n, struct extent, rb)->start);
	n = rb_find(&key, &root.rb_root, range_cmp);
	pr_info("lists: rb_find(300) %s\n", n ? "found" : "missing");
	for (i = 0; i < ARRAY_SIZE(r); i++)
		rb_erase_cached(&r[i].rb, &root);
}

static int __init lists_init(void)
{
	slide_example();
	dynamic_lists();
	hash_tables();
	lockless_list();
	xarray_demo();
	rbtree_demo();
	return 0;
}

static void __exit lists_exit(void)
{
}

module_init(lists_init);
module_exit(lists_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("list_head, hlist, llist, XArray and rbtree");
