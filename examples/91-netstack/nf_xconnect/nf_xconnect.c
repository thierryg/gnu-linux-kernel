// SPDX-License-Identifier: GPL-2.0
/*
 * nf_xconnect.c - the "tunnel in/out" hook of the 2007 slides, for 7.3.
 *
 * A PRE_ROUTING hook (priority NF_IP_PRI_FIRST) in the network namespace of
 * the process that loads the module. An IPv4 packet that enters on dev_a for
 * ip_b gets a new Ethernet header (destination mac_b, source = dev_b's
 * address) and is queued on dev_b with dev_queue_xmit(); the hook returns
 * NF_STOLEN, so routing (and ip_forward) never see it. Same thing from dev_b
 * for ip_a. Like the original, the TTL is not decremented.
 */
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/netfilter.h>
#include <linux/netfilter_ipv4.h>
#include <linux/hex.h>
#include <linux/inet.h>
#include <linux/ip.h>
#include <net/net_namespace.h>

static char *dev_a = "xa", *dev_b = "xb";
static char *ip_a = "10.0.1.1", *ip_b = "10.0.2.1";
static char *mac_a = "02:00:00:00:01:01", *mac_b = "02:00:00:00:02:01";
module_param(dev_a, charp, 0444);
module_param(dev_b, charp, 0444);
module_param(ip_a, charp, 0444);
module_param(ip_b, charp, 0444);
module_param(mac_a, charp, 0444);
module_param(mac_b, charp, 0444);

struct xc_dir {			/* one direction of the cross-connect */
	int in_ifindex, out_ifindex;
	__be32 daddr;		/* destination address that selects it */
	u8 dst_mac[ETH_ALEN];	/* next hop on the output side */
	atomic_long_t packets;
};

static struct xc_dir dirs[2];
static struct net *xc_net;

static unsigned int xc_hook(void *priv, struct sk_buff *skb,
			    const struct nf_hook_state *state)
{
	const struct iphdr *iph = ip_hdr(skb);
	struct net_device *out;
	struct xc_dir *d = NULL;
	struct ethhdr *eth;
	int i;

	for (i = 0; i < 2; i++)
		if (state->in->ifindex == dirs[i].in_ifindex &&
		    iph->daddr == dirs[i].daddr)
			d = &dirs[i];
	if (!d)
		return NF_ACCEPT;

	/* Hooks run under rcu_read_lock(): the _rcu lookup needs no refcount
	 * (2007: dev_get_by_name() took one and the code never released it). */
	out = dev_get_by_index_rcu(state->net, d->out_ifindex);
	if (!out || !netif_running(out))
		return NF_ACCEPT;

	/* Make the header area private and large enough before writing it:
	 * the skb may be a clone (tcpdump) or have too little headroom. */
	if (skb_cow_head(skb, ETH_HLEN))
		return NF_DROP;
	eth = skb_push(skb, ETH_HLEN);	/* 2007: sb->data -= 14; sb->len += 14 */
	skb_reset_mac_header(skb);
	ether_addr_copy(eth->h_dest, d->dst_mac);
	ether_addr_copy(eth->h_source, out->dev_addr);
	eth->h_proto = htons(ETH_P_IP);
	skb->dev = out;
	atomic_long_inc(&d->packets);

	/* 2007: spin_lock_bh(&dev->queue_lock); q->enqueue(); qdisc_run().
	 * Today the qdisc layer is private to the core: dev_queue_xmit()
	 * picks the TX queue, enqueues and runs the qdisc. It consumes the
	 * skb whatever happens, so we must return NF_STOLEN. */
	dev_queue_xmit(skb);
	return NF_STOLEN;
}

static const struct nf_hook_ops xc_ops = {
	.hook		= xc_hook,
	.pf		= NFPROTO_IPV4,
	.hooknum	= NF_INET_PRE_ROUTING,
	.priority	= NF_IP_PRI_FIRST,
};

static int xc_resolve(struct net *net, const char *name)
{
	struct net_device *dev;
	int ifindex;

	dev = dev_get_by_name(net, name);	/* takes a reference */
	if (!dev)
		return -ENODEV;
	ifindex = dev->ifindex;
	dev_put(dev);
	return ifindex;
}

static int xc_parse(void)
{
	int a, b;

	a = xc_resolve(xc_net, dev_a);
	b = xc_resolve(xc_net, dev_b);
	if (a < 0 || b < 0)
		return -ENODEV;
	/* direction 0: from dev_a to ip_b via dev_b; direction 1: reverse */
	dirs[0].in_ifindex = a;
	dirs[0].out_ifindex = b;
	dirs[1].in_ifindex = b;
	dirs[1].out_ifindex = a;
	dirs[0].daddr = in_aton(ip_b);
	dirs[1].daddr = in_aton(ip_a);
	if (!mac_pton(mac_b, dirs[0].dst_mac) ||
	    !mac_pton(mac_a, dirs[1].dst_mac))
		return -EINVAL;
	return 0;
}

static int __init xc_init(void)
{
	int err;

	/* the namespace of "ip netns exec NS insmod ...", kept until rmmod */
	xc_net = get_net(current->nsproxy->net_ns);
	err = xc_parse();
	if (!err)
		err = nf_register_net_hook(xc_net, &xc_ops);
	if (err) {
		put_net(xc_net);
		return err;
	}
	pr_info("nf_xconnect: %s <-> %s (%s, %s)\n", dev_a, dev_b, ip_a, ip_b);
	return 0;
}

static void __exit xc_exit(void)
{
	nf_unregister_net_hook(xc_net, &xc_ops);
	put_net(xc_net);
	pr_info("nf_xconnect: %ld packets a->b, %ld packets b->a\n",
		atomic_long_read(&dirs[0].packets),
		atomic_long_read(&dirs[1].packets));
}

module_init(xc_init);
module_exit(xc_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("Netfilter PRE_ROUTING cross-connect (modernized 2007 example)");
