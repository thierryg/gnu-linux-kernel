// SPDX-License-Identifier: GPL-2.0
/*
 * skbdemo.c - walk through the sk_buff API and print what each call does
 *             to head/data/tail/end, len/data_len and the reference counts.
 *
 * Everything runs once at load time; the module then stays loaded and
 * does nothing. Tested on Linux 7.3.8.
 */
#define pr_fmt(fmt) "skbdemo: " fmt
#include <linux/module.h>
#include <linux/skbuff.h>
#include <linux/netdevice.h>
#include <linux/gfp.h>

/* Offsets relative to skb->head: on 64-bit, tail and end are stored as
 * offsets (sk_buff_data_t is unsigned int); always use the helpers.
 */
static void show(const char *what, const struct sk_buff *skb)
{
	pr_info("%-26s data=+%-3ld tail=+%-3u end=+%-3u len=%-4u data_len=%-4u "
		"head=%-3u tail=%-4u truesize=%u\n", what,
		(long)(skb->data - skb->head),
		(unsigned int)(skb_tail_pointer(skb) - skb->head),
		skb_end_offset(skb), skb->len, skb->data_len,
		skb_headroom(skb), skb_tailroom(skb), skb->truesize);
}

static void show_refs(const char *what, const struct sk_buff *skb)
{
	pr_info("%-26s users=%u cloned=%u dataref=%d shared=%d header_cloned=%d\n",
		what, refcount_read(&skb->users), skb->cloned,
		atomic_read(&skb_shinfo(skb)->dataref), skb_shared(skb),
		skb_header_cloned(skb));
}

static void demo_layout(void)
{
	struct sk_buff *skb;
	u8 *p;

	pr_info("--- sizes ---\n");
	pr_info("sizeof(struct sk_buff)=%zu sizeof(struct skb_shared_info)=%zu\n",
		sizeof(struct sk_buff), sizeof(struct skb_shared_info));
	pr_info("NET_SKB_PAD=%d NET_IP_ALIGN=%d MAX_SKB_FRAGS=%d SKB_DATA_ALIGN(100)=%lu\n",
		(int)NET_SKB_PAD, NET_IP_ALIGN, (int)MAX_SKB_FRAGS,
		(unsigned long)SKB_DATA_ALIGN(100));

	pr_info("--- linear buffer: build a frame from the payload outwards ---\n");
	skb = alloc_skb(256, GFP_KERNEL);
	if (!skb)
		return;
	show("alloc_skb(256)", skb);
	skb_reserve(skb, 64);			/* room for the headers */
	show("skb_reserve(64)", skb);
	p = skb_put(skb, 100);			/* append payload */
	memset(p, 0xab, 100);
	show("skb_put(100)", skb);
	skb_push(skb, 8);			/* prepend a UDP header */
	skb_reset_transport_header(skb);
	show("skb_push(8) [udp]", skb);
	skb_push(skb, 20);			/* prepend an IPv4 header */
	skb_reset_network_header(skb);
	show("skb_push(20) [ip]", skb);
	skb_push(skb, 14);			/* prepend an Ethernet header */
	skb_reset_mac_header(skb);
	show("skb_push(14) [eth]", skb);
	pr_info("%-26s mac=+%u network=+%u transport=+%u\n", "header offsets",
		skb->mac_header, skb->network_header, skb->transport_header);
	skb_pull(skb, 14);			/* what eth_type_trans() does */
	show("skb_pull(14)", skb);
	skb_trim(skb, 60);			/* cut padding at the end */
	show("skb_trim(60)", skb);
	consume_skb(skb);			/* normal end of life: no drop */

	pr_info("--- driver RX pattern (KDT2010 slides 227-228) ---\n");
	skb = netdev_alloc_skb(NULL, 64 + NET_IP_ALIGN);
	if (!skb)
		return;
	show("netdev_alloc_skb(64+2)", skb);
	skb_reserve(skb, NET_IP_ALIGN);
	show("skb_reserve(NET_IP_ALIGN)", skb);
	skb_copy_to_linear_data(skb, page_address(ZERO_PAGE(0)), 64);
	show("skb_copy_to_linear_data", skb);
	skb_put(skb, 64);
	show("skb_put(64)", skb);
	consume_skb(skb);
}

static void demo_clone_copy(void)
{
	struct sk_buff *skb, *clone, *copy, *ref;

	pr_info("--- clone, copy, get ---\n");
	skb = alloc_skb(1500, GFP_KERNEL);
	if (!skb)
		return;
	skb_reserve(skb, 128);
	skb_put(skb, 1000);
	show_refs("original", skb);

	ref = skb_get(skb);			/* second user of the same skb */
	show_refs("after skb_get", skb);
	kfree_skb(ref);				/* drops the extra reference only */

	clone = skb_clone(skb, GFP_KERNEL);	/* new sk_buff, same data */
	if (!clone)
		goto out;
	show_refs("original after skb_clone", skb);
	pr_info("%-26s same data buffer: %s\n", "clone",
		clone->head == skb->head ? "yes" : "no");

	/* Writing to headers of a cloned skb requires a private copy. */
	if (skb_cow_head(clone, 0) == 0)
		pr_info("%-26s private head now: %s\n", "skb_cow_head(clone)",
			clone->head != skb->head ? "yes" : "no");
	show_refs("original after cow", skb);
	consume_skb(clone);

	copy = skb_copy(skb, GFP_KERNEL);	/* new sk_buff, new data */
	if (copy) {
		pr_info("%-26s same data buffer: %s, truesize %u\n", "skb_copy",
			copy->head == skb->head ? "yes" : "no", copy->truesize);
		consume_skb(copy);
	}
out:
	consume_skb(skb);
}

static void demo_nonlinear(void)
{
	struct sk_buff *skb;
	struct page *page;

	pr_info("--- non-linear skb: linear head + page fragment ---\n");
	skb = alloc_skb(128, GFP_KERNEL);
	page = alloc_page(GFP_KERNEL);
	if (!skb || !page)
		goto out;
	skb_put(skb, 54);			/* headers in the linear part */
	memset(page_address(page), 0x5a, PAGE_SIZE);
	skb_add_rx_frag(skb, 0, page, 0, 1400, PAGE_SIZE);	/* payload */
	page = NULL;				/* now owned by the skb */
	show("skb_add_rx_frag(1400)", skb);
	pr_info("%-26s nr_frags=%u headlen=%u nonlinear=%d\n", "",
		skb_shinfo(skb)->nr_frags, skb_headlen(skb),
		skb_is_nonlinear(skb));
	if (pskb_may_pull(skb, 54 + 40))	/* need 40 more bytes linear */
		show("pskb_may_pull(94)", skb);
	if (!skb_linearize(skb))
		show("skb_linearize", skb);
	pr_info("%-26s nr_frags=%u headlen=%u nonlinear=%d\n", "",
		skb_shinfo(skb)->nr_frags, skb_headlen(skb),
		skb_is_nonlinear(skb));
out:
	if (page)
		__free_page(page);
	consume_skb(skb);			/* consume_skb(NULL) is a no-op */
}

/* noinline: called only from the __init function, it would otherwise be
 * inlined into .init.text, freed after loading, and the drop location
 * reported by the skb:kfree_skb tracepoint could not be symbolized.
 */
static noinline void demo_queue(void)
{
	struct sk_buff_head q;
	struct sk_buff *skb;
	int i;

	pr_info("--- sk_buff_head queue ---\n");
	skb_queue_head_init(&q);		/* next = prev = &q, qlen 0, lock */
	for (i = 1; i <= 4; i++) {
		skb = alloc_skb(64, GFP_KERNEL);
		if (!skb)
			break;
		skb->mark = i;
		if (i == 4)
			skb_queue_head(&q, skb);	/* jump the queue */
		else
			skb_queue_tail(&q, skb);
	}
	pr_info("skb_queue_len=%u empty=%d peek=%u peek_tail=%u\n",
		skb_queue_len(&q), skb_queue_empty(&q),
		skb_peek(&q)->mark, skb_peek_tail(&q)->mark);
	skb = skb_dequeue(&q);
	pr_info("skb_dequeue -> mark %u, len now %u\n", skb->mark,
		skb_queue_len(&q));
	consume_skb(skb);
	skb = skb_dequeue_tail(&q);
	pr_info("skb_dequeue_tail -> mark %u, len now %u\n", skb->mark,
		skb_queue_len(&q));
	/* A drop with an explicit reason: visible in the skb:kfree_skb
	 * tracepoint (see dropwatch.sh).
	 */
	kfree_skb_reason(skb, SKB_DROP_REASON_PKT_TOO_SMALL);
	skb_queue_purge(&q);			/* reason QUEUE_PURGE */
	pr_info("skb_queue_purge -> len %u empty=%d\n", skb_queue_len(&q),
		skb_queue_empty(&q));
}

static int __init skbdemo_init(void)
{
	demo_layout();
	demo_clone_copy();
	demo_nonlinear();
	demo_queue();
	return 0;
}

static void __exit skbdemo_exit(void)
{
}

module_init(skbdemo_init);
module_exit(skbdemo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("sk_buff API walk-through");
