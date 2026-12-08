// SPDX-License-Identifier: GPL-2.0
/*
 * arptap.c - "packet handling" hooks (struct packet_type, dev_add_pack()):
 *
 *   arp_pt  type ETH_P_ARP, no device: protocol handler in the global
 *           ptype_base hash, called for every received ARP frame, in
 *           every network namespace, next to the kernel's own arp_rcv();
 *   all_pt  type ETH_P_ALL bound to one device (pt.dev): a tap on the
 *           device's ptype_all list, called for received AND transmitted
 *           frames (dev_queue_xmit_nit() on the TX side).
 *
 * The skb a handler receives is shared (its reference count was raised by
 * deliver_skb()): read it, never modify it, and release it with
 * consume_skb() so that it does not show up as a drop.
 *
 *   insmod arptap.ko ifname=vnic0
 * Tested on Linux 7.3.8.
 */
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/if_arp.h>
#include <linux/skbuff.h>

static char *ifname = "vnic0";
module_param(ifname, charp, 0444);

static atomic_t n_rx, n_tx, n_arp;
static struct net_device *tap_dev;
static netdevice_tracker tap_tracker;

static int arp_tap_rcv(struct sk_buff *skb, struct net_device *dev,
		       struct packet_type *pt, struct net_device *orig_dev)
{
	struct {
		struct arphdr ah;
		u8 sha[ETH_ALEN];
		__be32 sip;
		u8 tha[ETH_ALEN];
		__be32 tip;
	} __packed _a, *a;

	/* skb->data is at the ARP header (eth_type_trans() pulled the MAC
	 * header); copy the bytes out, they may sit in a page fragment.
	 */
	a = skb_header_pointer(skb, 0, sizeof(_a), &_a);
	if (a && a->ah.ar_hrd == htons(ARPHRD_ETHER) && a->ah.ar_pln == 4) {
		atomic_inc(&n_arp);
		if (a->ah.ar_op == htons(ARPOP_REQUEST))
			pr_info("arptap: %s: who-has %pI4 tell %pI4 (%pM)\n",
				dev->name, &a->tip, &a->sip, a->sha);
		else if (a->ah.ar_op == htons(ARPOP_REPLY))
			pr_info("arptap: %s: %pI4 is-at %pM\n", dev->name,
				&a->sip, a->sha);
	}
	consume_skb(skb);	/* drop our reference, not a packet drop */
	return NET_RX_SUCCESS;
}

static int all_tap_rcv(struct sk_buff *skb, struct net_device *dev,
		       struct packet_type *pt, struct net_device *orig_dev)
{
	if (skb->pkt_type == PACKET_OUTGOING)	/* set by dev_queue_xmit_nit */
		atomic_inc(&n_tx);
	else
		atomic_inc(&n_rx);
	consume_skb(skb);
	return NET_RX_SUCCESS;
}

static struct packet_type arp_pt = {
	.type = cpu_to_be16(ETH_P_ARP),
	.func = arp_tap_rcv,
};

static struct packet_type all_pt = {
	.type = cpu_to_be16(ETH_P_ALL),
	.func = all_tap_rcv,
};

static int __init arptap_init(void)
{
	tap_dev = netdev_get_by_name(&init_net, ifname, &tap_tracker,
				     GFP_KERNEL);
	if (!tap_dev)
		return -ENODEV;
	all_pt.dev = tap_dev;	/* without dev or af_packet_net: WARN, ignored */
	dev_add_pack(&arp_pt);
	dev_add_pack(&all_pt);
	pr_info("arptap: ETH_P_ARP handler + ETH_P_ALL tap on %s\n", ifname);
	return 0;
}

static void __exit arptap_exit(void)
{
	dev_remove_pack(&all_pt);	/* includes synchronize_net() */
	dev_remove_pack(&arp_pt);
	netdev_put(tap_dev, &tap_tracker);
	pr_info("arptap: %s: rx %d tx %d frames, %d ARP frames seen\n", ifname,
		atomic_read(&n_rx), atomic_read(&n_tx), atomic_read(&n_arp));
}

module_init(arptap_init);
module_exit(arptap_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("ARP and ETH_P_ALL packet_type handlers");
