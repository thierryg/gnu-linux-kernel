// SPDX-License-Identifier: GPL-2.0
/*
 * skbtx.c - build Ethernet/IPv4/UDP frames by hand in an sk_buff and
 *           transmit them with dev_queue_xmit(), bypassing the socket
 *           layer, the routing table and the neighbour (ARP) cache.
 *
 *   insmod skbtx.ko ifname=vnic0 saddr=10.9.0.1 daddr=10.9.0.2 \
 *          dmac=aa:bb:cc:dd:ee:ff dport=5555 count=3 [bad_csum=1]
 *
 * Tested on Linux 7.3.8.
 */
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/hex.h>
#include <linux/inet.h>
#include <linux/ip.h>
#include <linux/udp.h>
#include <net/ip.h>
#include <net/checksum.h>

static char *ifname = "vnic0";
static char *saddr = "10.9.0.1";
static char *daddr = "10.9.0.2";
static char *dmac = "ff:ff:ff:ff:ff:ff";
static char *payload = "hello from skbtx";
static ushort sport = 4444, dport = 5555;
static uint count = 1;
static bool bad_csum;

module_param(ifname, charp, 0444);
module_param(saddr, charp, 0444);
module_param(daddr, charp, 0444);
module_param(dmac, charp, 0444);
module_param(payload, charp, 0444);
module_param(sport, ushort, 0444);
module_param(dport, ushort, 0444);
module_param(count, uint, 0444);
module_param(bad_csum, bool, 0444);
MODULE_PARM_DESC(bad_csum, "Corrupt the UDP checksum (to watch the drop)");

#define SHOW(step) pr_info("skbtx: %-22s headroom=%-3u len=%-3u data=+%ld\n", \
			   step, skb_headroom(skb), skb->len,                 \
			   (long)(skb->data - skb->head))

static int skbtx_one(struct net_device *dev, __be32 src, __be32 dst,
		     const u8 *mac, u16 seq, bool verbose)
{
	int plen = strlen(payload), ulen = sizeof(struct udphdr) + plen;
	int hlen = LL_RESERVED_SPACE(dev), tlen = dev->needed_tailroom;
	struct sk_buff *skb;
	struct udphdr *uh;
	struct iphdr *iph;

	skb = alloc_skb(hlen + sizeof(*iph) + ulen + tlen, GFP_KERNEL);
	if (!skb)
		return -ENOMEM;
	if (verbose)
		SHOW("alloc_skb");
	/* Headroom for every header pushed later: link layer + IP + UDP.
	 * Reserving only LL_RESERVED_SPACE(dev) ends in skb_under_panic().
	 */
	skb_reserve(skb, hlen + sizeof(*iph) + sizeof(*uh));
	if (verbose)
		SHOW("skb_reserve(hdrs)");
	skb_put_data(skb, payload, plen);	/* skb_put() + memcpy() */
	if (verbose)
		SHOW("skb_put_data(payload)");

	uh = skb_push(skb, sizeof(*uh));
	skb_reset_transport_header(skb);
	uh->source = htons(sport);
	uh->dest = htons(dport);
	uh->len = htons(ulen);
	uh->check = 0;
	uh->check = csum_tcpudp_magic(src, dst, ulen, IPPROTO_UDP,
				      csum_partial(uh, ulen, 0));
	if (!uh->check)
		uh->check = CSUM_MANGLED_0;
	if (bad_csum)
		uh->check ^= htons(0x1234);
	if (verbose)
		SHOW("skb_push(udphdr)");

	iph = skb_push(skb, sizeof(*iph));
	skb_reset_network_header(skb);
	iph->version = 4;
	iph->ihl = 5;
	iph->tos = 0;
	iph->tot_len = htons(skb->len);
	iph->id = htons(seq);
	iph->frag_off = htons(IP_DF);
	iph->ttl = 64;
	iph->protocol = IPPROTO_UDP;
	iph->saddr = src;
	iph->daddr = dst;
	ip_send_check(iph);			/* IPv4 header checksum */
	if (verbose)
		SHOW("skb_push(iphdr)");

	skb->dev = dev;
	skb->protocol = htons(ETH_P_IP);
	skb->ip_summed = CHECKSUM_NONE;		/* checksums are complete */
	/* eth_header() through header_ops: pushes dst, src and EtherType */
	if (dev_hard_header(skb, dev, ETH_P_IP, mac, dev->dev_addr, skb->len) < 0) {
		kfree_skb(skb);
		return -EINVAL;
	}
	skb_reset_mac_header(skb);
	if (verbose)
		SHOW("dev_hard_header(eth)");

	/* qdisc -> driver; the skb belongs to the stack from now on */
	return dev_queue_xmit(skb);
}

static int __init skbtx_init(void)
{
	struct net_device *dev;
	__be32 src, dst;
	u8 mac[ETH_ALEN];
	uint i;
	int ret = 0;

	if (!in4_pton(saddr, -1, (u8 *)&src, -1, NULL) ||
	    !in4_pton(daddr, -1, (u8 *)&dst, -1, NULL) || !mac_pton(dmac, mac))
		return -EINVAL;
	dev = dev_get_by_name(&init_net, ifname);	/* takes a reference */
	if (!dev)
		return -ENODEV;
	for (i = 0; i < count; i++) {
		ret = skbtx_one(dev, src, dst, mac, i + 1, i == 0);
		pr_info("skbtx: frame %u -> %s: dev_queue_xmit() = %d\n", i + 1,
			ifname, ret);
		if (ret < 0)
			break;
	}
	dev_put(dev);
	return ret < 0 ? ret : 0;
}

static void __exit skbtx_exit(void)
{
}

module_init(skbtx_init);
module_exit(skbtx_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Hand-built UDP frames sent with dev_queue_xmit()");
