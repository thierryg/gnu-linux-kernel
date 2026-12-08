// SPDX-License-Identifier: GPL-2.0
/*
 * vnic.c - a pair of virtual Ethernet NICs wired back to back, with NAPI.
 *
 * vnic0 and vnic1 behave like two NICs joined by a crossover cable:
 * a frame sent on one is received on the other. The receive side is
 * written like a real NIC driver:
 *
 *   ndo_start_xmit()  puts the skb in the peer's RX "ring" (an sk_buff_head
 *                     limited to ring_size entries) and stops the TX queue
 *                     when the ring is full (netif_stop_queue);
 *   hrtimer           plays the role of the RX interrupt: it fires
 *                     irq_delay_us after the first frame (interrupt
 *                     coalescing) and calls napi_schedule();
 *   NAPI poll         dequeues up to "budget" frames, runs eth_type_trans()
 *                     and napi_gro_receive(), completes BQL on the sender,
 *                     wakes the sender's TX queue, then napi_complete_done()
 *                     and "unmasks the interrupt".
 *
 * Tested on Linux 7.3.8.
 */
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/ethtool.h>
#include <linux/hrtimer.h>
#include <linux/skbuff.h>
#include <linux/u64_stats_sync.h>
#include <linux/rtnetlink.h>

#define DRV_NAME	"vnic"
#define DRV_VERSION	"1.0"

static unsigned int ring_size = 256;
module_param(ring_size, uint, 0444);
MODULE_PARM_DESC(ring_size, "RX ring entries per device (default 256)");

static unsigned int irq_delay_us = 10;
module_param(irq_delay_us, uint, 0444);
MODULE_PARM_DESC(irq_delay_us, "Simulated RX interrupt delay in us (default 10)");

static unsigned int napi_weight = NAPI_POLL_WEIGHT;
module_param(napi_weight, uint, 0444);
MODULE_PARM_DESC(napi_weight, "NAPI weight (budget per poll, default 64)");

enum { VNIC_IRQ_PENDING };	/* bit in vnic_priv.flags: "interrupt masked" */

struct vnic_stats {		/* one writer per direction, see vnic_get_stats64 */
	u64 packets;
	u64 bytes;
	u64 dropped;
	struct u64_stats_sync syncp;
};

struct vnic_priv {
	struct net_device *dev;
	struct net_device *peer;	/* the other end of the "cable" */
	struct napi_struct napi;
	struct sk_buff_head rxq;	/* RX ring, filled by the peer's xmit */
	struct hrtimer irq_timer;	/* simulated RX interrupt */
	unsigned long flags;
	struct vnic_stats tx, rx;
	/* private counters exported through ethtool -S */
	atomic64_t irqs, polls, full_polls, tx_stops, tx_wakes;
};

static struct net_device *vnic_devs[2];

/* ---------------------------------------------------------------- RX ---- */

static enum hrtimer_restart vnic_irq(struct hrtimer *t)
{
	struct vnic_priv *priv = container_of(t, struct vnic_priv, irq_timer);

	/* Hard-IRQ context: do the minimum, defer the work to NET_RX_SOFTIRQ. */
	atomic64_inc(&priv->irqs);
	napi_schedule(&priv->napi);
	return HRTIMER_NORESTART;
}

/* "Raise the RX interrupt" of @priv unless it is already pending/masked. */
static void vnic_raise_irq(struct vnic_priv *priv)
{
	if (!test_and_set_bit(VNIC_IRQ_PENDING, &priv->flags))
		hrtimer_start(&priv->irq_timer, ns_to_ktime(irq_delay_us * 1000ULL),
			      HRTIMER_MODE_REL);
}

static int vnic_poll(struct napi_struct *napi, int budget)
{
	struct vnic_priv *priv = container_of(napi, struct vnic_priv, napi);
	struct net_device *dev = priv->dev;
	struct net_device *peer = priv->peer;
	unsigned int bytes = 0, rx_bytes = 0;
	struct sk_buff *skb;
	int done = 0;

	atomic64_inc(&priv->polls);
	while (done < budget && (skb = skb_dequeue(&priv->rxq))) {
		unsigned int len = skb->len;	/* frame length, MAC header included */

		bytes += len;
		skb->dev = dev;
		skb->protocol = eth_type_trans(skb, dev);	/* pulls 14 bytes */
		rx_bytes += skb->len;
		napi_gro_receive(napi, skb);
		done++;
	}

	u64_stats_update_begin(&priv->rx.syncp);
	priv->rx.packets += done;
	priv->rx.bytes += rx_bytes;
	u64_stats_update_end(&priv->rx.syncp);

	/* TX completion for the sender: byte queue limits, then flow control. */
	if (done) {
		netdev_completed_queue(peer, done, bytes);
		if (netif_queue_stopped(peer) &&
		    skb_queue_len(&priv->rxq) < ring_size / 2) {
			atomic64_inc(&((struct vnic_priv *)netdev_priv(peer))->tx_wakes);
			netif_wake_queue(peer);
		}
	}

	if (done < budget) {
		if (napi_complete_done(napi, done)) {
			/* Unmask the "interrupt", then re-check the ring: a frame
			 * queued between the last dequeue and the unmask would
			 * otherwise wait for the next one.
			 */
			clear_bit(VNIC_IRQ_PENDING, &priv->flags);
			smp_mb__after_atomic();
			if (!skb_queue_empty(&priv->rxq))
				vnic_raise_irq(priv);
		}
	} else {
		atomic64_inc(&priv->full_polls);	/* budget exhausted */
	}
	return done;
}

/* ---------------------------------------------------------------- TX ---- */

static netdev_tx_t vnic_xmit(struct sk_buff *skb, struct net_device *dev)
{
	struct vnic_priv *priv = netdev_priv(dev);
	struct vnic_priv *ppriv = netdev_priv(priv->peer);
	unsigned int len = skb->len;

	enum skb_drop_reason reason = SKB_DROP_REASON_DEV_READY;

	if (!netif_running(priv->peer) || skb_orphan_frags(skb, GFP_ATOMIC))
		goto drop;

	skb_tx_timestamp(skb);
	/* The frame leaves this host: release the socket memory accounting
	 * (a real NIC does it at TX completion) and scrub per-netns state.
	 */
	skb_orphan(skb);
	skb_scrub_packet(skb, !net_eq(dev_net(dev), dev_net(priv->peer)));

	if (skb_queue_len(&ppriv->rxq) >= ring_size) {
		reason = SKB_DROP_REASON_FULL_RING;	/* we stop before: rare */
		goto drop;
	}

	netdev_sent_queue(dev, len);		/* BQL accounting */
	skb_queue_tail(&ppriv->rxq, skb);

	u64_stats_update_begin(&priv->tx.syncp);
	priv->tx.packets++;
	priv->tx.bytes += len;
	u64_stats_update_end(&priv->tx.syncp);

	if (skb_queue_len(&ppriv->rxq) >= ring_size) {
		netif_stop_queue(dev);
		atomic64_inc(&priv->tx_stops);
		/* Re-check: the peer may have drained the ring meanwhile. */
		smp_mb__after_atomic();
		if (skb_queue_len(&ppriv->rxq) < ring_size / 2)
			netif_wake_queue(dev);
	}
	vnic_raise_irq(ppriv);
	return NETDEV_TX_OK;

drop:
	u64_stats_update_begin(&priv->tx.syncp);
	priv->tx.dropped++;
	u64_stats_update_end(&priv->tx.syncp);
	kfree_skb_reason(skb, reason);
	return NETDEV_TX_OK;
}

/* ------------------------------------------------------- open / stop ---- */

/* Drop the frames nobody will receive, and complete them on the sender so
 * that its BQL in-flight count does not stay stuck.
 */
static void vnic_purge_rx(struct vnic_priv *priv)
{
	unsigned int pkts = 0, bytes = 0;
	struct sk_buff *skb;

	while ((skb = skb_dequeue(&priv->rxq))) {
		pkts++;
		bytes += skb->len;
		kfree_skb_reason(skb, SKB_DROP_REASON_QUEUE_PURGE);
	}
	if (pkts)
		netdev_completed_queue(priv->peer, pkts, bytes);
}

static int vnic_open(struct net_device *dev)
{
	struct vnic_priv *priv = netdev_priv(dev);

	netdev_reset_queue(dev);
	napi_enable(&priv->napi);
	netif_start_queue(dev);
	if (netif_running(priv->peer)) {	/* both ends up: link up */
		netif_carrier_on(dev);
		netif_carrier_on(priv->peer);
	}
	netdev_info(dev, "open (peer %s, ring %u, irq delay %u us, weight %u)\n",
		    priv->peer->name, ring_size, irq_delay_us, napi_weight);
	return 0;
}

static int vnic_stop(struct net_device *dev)
{
	struct vnic_priv *priv = netdev_priv(dev);

	netif_stop_queue(dev);
	netif_carrier_off(dev);
	netif_carrier_off(priv->peer);
	hrtimer_cancel(&priv->irq_timer);
	napi_disable(&priv->napi);
	clear_bit(VNIC_IRQ_PENDING, &priv->flags);
	vnic_purge_rx(priv);
	netdev_info(dev, "stop\n");
	return 0;
}

static void vnic_get_stats64(struct net_device *dev,
			     struct rtnl_link_stats64 *s)
{
	struct vnic_priv *priv = netdev_priv(dev);
	unsigned int start;

	do {
		start = u64_stats_fetch_begin(&priv->tx.syncp);
		s->tx_packets = priv->tx.packets;
		s->tx_bytes = priv->tx.bytes;
		s->tx_dropped = priv->tx.dropped;
	} while (u64_stats_fetch_retry(&priv->tx.syncp, start));
	do {
		start = u64_stats_fetch_begin(&priv->rx.syncp);
		s->rx_packets = priv->rx.packets;
		s->rx_bytes = priv->rx.bytes;
	} while (u64_stats_fetch_retry(&priv->rx.syncp, start));
}

static const struct net_device_ops vnic_netdev_ops = {
	.ndo_open		= vnic_open,
	.ndo_stop		= vnic_stop,
	.ndo_start_xmit		= vnic_xmit,
	.ndo_get_stats64	= vnic_get_stats64,
	.ndo_set_mac_address	= eth_mac_addr,
	.ndo_validate_addr	= eth_validate_addr,
};

/* ----------------------------------------------------------- ethtool ---- */

static void vnic_get_drvinfo(struct net_device *dev,
			     struct ethtool_drvinfo *info)
{
	strscpy(info->driver, DRV_NAME, sizeof(info->driver));
	strscpy(info->version, DRV_VERSION, sizeof(info->version));
	strscpy(info->bus_info, "virtual", sizeof(info->bus_info));
}

static int vnic_get_link_ksettings(struct net_device *dev,
				   struct ethtool_link_ksettings *cmd)
{
	ethtool_link_ksettings_zero_link_mode(cmd, supported);
	ethtool_link_ksettings_add_link_mode(cmd, supported, 10000baseT_Full);
	cmd->base.speed = SPEED_10000;
	cmd->base.duplex = DUPLEX_FULL;
	cmd->base.port = PORT_OTHER;
	cmd->base.autoneg = AUTONEG_DISABLE;
	return 0;
}

static const char vnic_stat_names[][ETH_GSTRING_LEN] = {
	"irqs", "napi_polls", "napi_full_budget", "tx_queue_stops", "tx_queue_wakes",
};

static int vnic_get_sset_count(struct net_device *dev, int sset)
{
	return sset == ETH_SS_STATS ? ARRAY_SIZE(vnic_stat_names) : -EOPNOTSUPP;
}

static void vnic_get_strings(struct net_device *dev, u32 sset, u8 *buf)
{
	if (sset == ETH_SS_STATS)
		memcpy(buf, vnic_stat_names, sizeof(vnic_stat_names));
}

static void vnic_get_ethtool_stats(struct net_device *dev,
				   struct ethtool_stats *stats, u64 *data)
{
	struct vnic_priv *priv = netdev_priv(dev);

	data[0] = atomic64_read(&priv->irqs);
	data[1] = atomic64_read(&priv->polls);
	data[2] = atomic64_read(&priv->full_polls);
	data[3] = atomic64_read(&priv->tx_stops);
	data[4] = atomic64_read(&priv->tx_wakes);
}

static const struct ethtool_ops vnic_ethtool_ops = {
	.get_drvinfo		= vnic_get_drvinfo,
	.get_link		= ethtool_op_get_link,
	.get_link_ksettings	= vnic_get_link_ksettings,
	.get_sset_count		= vnic_get_sset_count,
	.get_strings		= vnic_get_strings,
	.get_ethtool_stats	= vnic_get_ethtool_stats,
};

/* ------------------------------------------------------ module setup ---- */

static struct net_device *vnic_create(void)
{
	struct net_device *dev;
	struct vnic_priv *priv;

	dev = alloc_etherdev(sizeof(*priv));	/* ether_setup() + priv area */
	if (!dev)
		return NULL;
	strscpy(dev->name, "vnic%d", IFNAMSIZ);	/* %d resolved at register */
	dev->netdev_ops = &vnic_netdev_ops;
	dev->ethtool_ops = &vnic_ethtool_ops;
	dev->features = NETIF_F_SG | NETIF_F_HW_CSUM | NETIF_F_HIGHDMA |
			NETIF_F_GSO_SOFTWARE | NETIF_F_RXCSUM;
	dev->hw_features = dev->features;	/* all toggled by ethtool -K */
	dev->min_mtu = ETH_MIN_MTU;
	dev->max_mtu = ETH_MAX_MTU;
	eth_hw_addr_random(dev);

	priv = netdev_priv(dev);
	priv->dev = dev;
	skb_queue_head_init(&priv->rxq);
	u64_stats_init(&priv->tx.syncp);
	u64_stats_init(&priv->rx.syncp);
	hrtimer_setup(&priv->irq_timer, vnic_irq, CLOCK_MONOTONIC,
		      HRTIMER_MODE_REL);
	netif_napi_add_weight(dev, &priv->napi, vnic_poll, napi_weight);
	return dev;
}

static void vnic_destroy(struct net_device *dev)
{
	struct vnic_priv *priv = netdev_priv(dev);

	hrtimer_cancel(&priv->irq_timer);	/* a late "IRQ" from the peer */
	skb_queue_purge(&priv->rxq);
	netif_napi_del(&priv->napi);
	free_netdev(dev);
}

static int __init vnic_init(void)
{
	int i, err;

	if (!ring_size || !napi_weight)
		return -EINVAL;
	for (i = 0; i < 2; i++) {
		vnic_devs[i] = vnic_create();
		if (!vnic_devs[i]) {
			err = -ENOMEM;
			goto err_alloc;
		}
	}
	((struct vnic_priv *)netdev_priv(vnic_devs[0]))->peer = vnic_devs[1];
	((struct vnic_priv *)netdev_priv(vnic_devs[1]))->peer = vnic_devs[0];

	for (i = 0; i < 2; i++) {
		err = register_netdev(vnic_devs[i]);	/* takes RTNL itself */
		if (err)
			goto err_reg;
		netif_carrier_off(vnic_devs[i]);
	}
	pr_info("vnic: registered %s <-> %s\n", vnic_devs[0]->name,
		vnic_devs[1]->name);
	return 0;

err_reg:
	while (--i >= 0)
		unregister_netdev(vnic_devs[i]);
	i = 2;
err_alloc:
	while (--i >= 0)
		vnic_destroy(vnic_devs[i]);
	return err;
}

static void __exit vnic_exit(void)
{
	/* One RTNL section: both ends are closed before either is freed. */
	rtnl_lock();
	unregister_netdevice(vnic_devs[0]);
	unregister_netdevice(vnic_devs[1]);
	rtnl_unlock();		/* runs netdev_run_todo(): waits for references */
	vnic_destroy(vnic_devs[0]);
	vnic_destroy(vnic_devs[1]);
	pr_info("vnic: unloaded\n");
}

module_init(vnic_init);
module_exit(vnic_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("maintainer@example.invalid");
MODULE_DESCRIPTION("Two back-to-back virtual Ethernet NICs with NAPI");
MODULE_VERSION(DRV_VERSION);
MODULE_ALIAS("netdev-vnic0");
