// SPDX-License-Identifier: GPL-2.0
/*
 * sdkcan.c - SDK template: a CAN controller driver on the CAN device
 * framework (drivers/net/can/dev/), i.e. a network device of type ARPHRD_CAN.
 *
 * What the framework does: netlink configuration ("ip link set canX type can
 * bitrate 500000 ..."), bit-timing calculation from the controller's
 * constraints (struct can_bittiming_const + clock), the echo skb mechanism
 * (a frame sent by a local socket is looped back to the other local sockets
 * only once it really went out on the bus), error state handling
 * (error-active / warning / passive / bus-off), restart.
 * What the driver does: start/stop the controller, transmit a frame
 * (ndo_start_xmit), report received frames (alloc_can_skb + netif_rx),
 * TX completion (can_get_echo_skb), and errors (alloc_can_err_skb).
 *
 * The "controllers" here are ndevs interfaces sdkcan0, sdkcan1... on one
 * virtual bus. A frame takes the time its bits need at the configured
 * bitrate (an hrtimer), then is received by every other started node. If no
 * other node is started, nobody acknowledges: the sender gets an ACK error
 * and its transmit error counter grows by 8, as on a real bus, up to the
 * error-passive state (TEC >= 128) and bus-off (TEC >= 256).
 *
 * Locking: sdkcan_bus_lock (spinlock, BH-safe) protects the bus membership
 * and each node's error counters; the TX path is serialized by the stack
 * (one frame in flight: the queue is stopped until completion).
 */
#include <linux/can.h>
#include <linux/can/dev.h>
#include <linux/can/skb.h>
#include <linux/ethtool.h>
#include <linux/hrtimer.h>
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/units.h>

#define SDKCAN_MAX	4

static unsigned int ndevs = 2;
module_param(ndevs, uint, 0444);
MODULE_PARM_DESC(ndevs, "number of CAN interfaces on the virtual bus (1..4)");

struct sdkcan {
	struct can_priv can;		/* must be first: netdev_priv() is a can_priv */
	struct net_device *dev;
	struct hrtimer tx_timer;	/* end of the frame on the wire */
	struct can_frame tx_frame;	/* the frame in flight */
	bool started;			/* [bus lock] between open and stop */
	u16 txerr, rxerr;		/* [bus lock] error counters */
};

static struct sdkcan *sdkcan_nodes[SDKCAN_MAX];
static DEFINE_SPINLOCK(sdkcan_bus_lock);

/* Bit-timing limits of the (imaginary) controller; 8 MHz CAN clock. */
static const struct can_bittiming_const sdkcan_bittiming_const = {
	.name = "sdkcan",
	.tseg1_min = 1,
	.tseg1_max = 16,
	.tseg2_min = 1,
	.tseg2_max = 8,
	.sjw_max = 4,
	.brp_min = 1,
	.brp_max = 64,
	.brp_inc = 1,
};

static enum can_state sdkcan_state_of(u16 err)
{
	if (err >= 256)
		return CAN_STATE_BUS_OFF;
	if (err >= 128)
		return CAN_STATE_ERROR_PASSIVE;
	if (err >= 96)
		return CAN_STATE_ERROR_WARNING;
	return CAN_STATE_ERROR_ACTIVE;
}

/* Deliver a frame to one receiving node. Softirq context. */
static void sdkcan_rx(struct sdkcan *n, const struct can_frame *src)
{
	struct net_device *dev = n->dev;
	struct can_frame *cf;
	struct sk_buff *skb;

	skb = alloc_can_skb(dev, &cf);
	if (!skb) {
		dev->stats.rx_dropped++;
		return;
	}
	*cf = *src;
	dev->stats.rx_packets++;
	if (!(cf->can_id & CAN_RTR_FLAG))
		dev->stats.rx_bytes += cf->len;
	netif_rx(skb);
}

/* Report an error and a possible state change on 'n'. Bus lock held. */
static void sdkcan_tx_error(struct sdkcan *n)
{
	struct net_device *dev = n->dev;
	enum can_state old = n->can.state, new;
	struct can_frame *cf;
	struct sk_buff *skb;

	n->txerr = min(n->txerr + 8, 256);
	new = sdkcan_state_of(n->txerr);
	dev->stats.tx_errors++;
	n->can.can_stats.bus_error++;

	skb = alloc_can_err_skb(dev, &cf);
	if (skb) {
		cf->can_id |= CAN_ERR_ACK | CAN_ERR_CNT;
		cf->data[6] = min_t(u16, n->txerr, 255);
		cf->data[7] = n->rxerr;
	}
	if (new != old) {
		/* Updates can.state, the counters in can_stats, and cf. */
		can_change_state(dev, skb ? cf : NULL, new, CAN_STATE_ERROR_ACTIVE);
		if (new == CAN_STATE_BUS_OFF)
			can_bus_off(dev);	/* stops the queue; restart-ms applies */
	}
	if (skb)
		netif_rx(skb);
}

/* The frame has been on the wire long enough: ACK or no ACK. */
static enum hrtimer_restart sdkcan_tx_done(struct hrtimer *t)
{
	struct sdkcan *n = container_of(t, struct sdkcan, tx_timer);
	struct net_device *dev = n->dev;
	unsigned long flags;
	bool acked = false;
	int i;

	spin_lock_irqsave(&sdkcan_bus_lock, flags);
	for (i = 0; i < SDKCAN_MAX; i++) {
		struct sdkcan *r = sdkcan_nodes[i];

		if (r && r != n && r->started &&
		    !(r->can.ctrlmode & CAN_CTRLMODE_LISTENONLY)) {
			sdkcan_rx(r, &n->tx_frame);
			acked = true;
		}
	}
	if (acked) {
		if (n->txerr)
			n->txerr--;
		dev->stats.tx_packets++;
		/* Loop the frame back to local sockets (IFF_ECHO), free the slot. */
		dev->stats.tx_bytes += can_get_echo_skb(dev, 0, NULL);
	} else {
		can_free_echo_skb(dev, 0, NULL);
		sdkcan_tx_error(n);
	}
	if (n->can.state != CAN_STATE_BUS_OFF)
		netif_wake_queue(dev);
	spin_unlock_irqrestore(&sdkcan_bus_lock, flags);
	return HRTIMER_NORESTART;
}

/*
 * ndo_start_xmit(): softirq/process context, BH disabled, one call at a
 * time per queue. Must not sleep. Keep the skb for the echo, start the
 * "transmission", stop the queue until it completes (one TX mailbox).
 */
static netdev_tx_t sdkcan_start_xmit(struct sk_buff *skb, struct net_device *dev)
{
	struct sdkcan *n = netdev_priv(dev);
	unsigned int bits;
	u64 ns;

	/* Drops invalid frames and frames sent in listen-only mode. */
	if (can_dev_dropped_skb(dev, skb))
		return NETDEV_TX_OK;

	n->tx_frame = *(struct can_frame *)skb->data;
	netif_stop_queue(dev);
	can_put_echo_skb(skb, dev, 0, 0);

	/* About 47 bits of overhead + 8 per data byte (no stuffing). */
	bits = 47 + 8 * n->tx_frame.len;
	ns = div_u64((u64)bits * NSEC_PER_SEC, n->can.bittiming.bitrate);
	hrtimer_start(&n->tx_timer, ns_to_ktime(ns), HRTIMER_MODE_REL_SOFT);
	return NETDEV_TX_OK;
}

/* ip link set up: check bit timing (open_candev), start the controller. */
static int sdkcan_open(struct net_device *dev)
{
	struct sdkcan *n = netdev_priv(dev);
	int ret;

	ret = open_candev(dev);		/* -EINVAL if no bitrate configured */
	if (ret)
		return ret;
	spin_lock_bh(&sdkcan_bus_lock);
	n->txerr = 0;
	n->rxerr = 0;
	n->can.state = CAN_STATE_ERROR_ACTIVE;
	n->started = true;
	spin_unlock_bh(&sdkcan_bus_lock);
	netif_start_queue(dev);
	netdev_info(dev, "started at %u bit/s (sample point %u.%u%%)\n",
		    n->can.bittiming.bitrate, n->can.bittiming.sample_point / 10,
		    n->can.bittiming.sample_point % 10);
	return 0;
}

static int sdkcan_stop(struct net_device *dev)
{
	struct sdkcan *n = netdev_priv(dev);

	netif_stop_queue(dev);
	hrtimer_cancel(&n->tx_timer);
	spin_lock_bh(&sdkcan_bus_lock);
	n->started = false;
	n->can.state = CAN_STATE_STOPPED;
	spin_unlock_bh(&sdkcan_bus_lock);
	can_free_echo_skb(dev, 0, NULL);
	close_candev(dev);
	return 0;
}

/* "ip link set canX type can restart" or restart-ms after bus-off. */
static int sdkcan_set_mode(struct net_device *dev, enum can_mode mode)
{
	struct sdkcan *n = netdev_priv(dev);

	if (mode != CAN_MODE_START)
		return -EOPNOTSUPP;
	spin_lock_bh(&sdkcan_bus_lock);
	n->txerr = 0;
	n->rxerr = 0;
	n->can.state = CAN_STATE_ERROR_ACTIVE;
	spin_unlock_bh(&sdkcan_bus_lock);
	netif_wake_queue(dev);
	return 0;
}

/* "ip -details link show": berr-counter tx N rx M */
static int sdkcan_get_berr_counter(const struct net_device *dev,
				   struct can_berr_counter *bec)
{
	const struct sdkcan *n = netdev_priv(dev);

	bec->txerr = n->txerr;
	bec->rxerr = n->rxerr;
	return 0;
}

static const struct net_device_ops sdkcan_netdev_ops = {
	.ndo_open = sdkcan_open,
	.ndo_stop = sdkcan_stop,
	.ndo_start_xmit = sdkcan_start_xmit,
};

static const struct ethtool_ops sdkcan_ethtool_ops = {
	.get_ts_info = ethtool_op_get_ts_info,
};

static void sdkcan_cleanup(void)
{
	int i;

	for (i = SDKCAN_MAX - 1; i >= 0; i--) {
		struct sdkcan *n = sdkcan_nodes[i];

		if (!n)
			continue;
		unregister_candev(n->dev);	/* calls ndo_stop if up */
		spin_lock_bh(&sdkcan_bus_lock);
		sdkcan_nodes[i] = NULL;
		spin_unlock_bh(&sdkcan_bus_lock);
		free_candev(n->dev);
	}
}

static int __init sdkcan_init(void)
{
	struct net_device *dev;
	struct sdkcan *n;
	int i, ret;

	if (ndevs < 1 || ndevs > SDKCAN_MAX)
		return -EINVAL;
	for (i = 0; i < ndevs; i++) {
		/* One echo slot: one frame in flight at a time. */
		dev = alloc_candev(sizeof(*n), 1);
		if (!dev) {
			ret = -ENOMEM;
			goto err;
		}
		snprintf(dev->name, IFNAMSIZ, "sdkcan%d", i);
		dev->netdev_ops = &sdkcan_netdev_ops;
		dev->ethtool_ops = &sdkcan_ethtool_ops;
		dev->flags |= IFF_ECHO;		/* we do the local echo */
		n = netdev_priv(dev);
		n->dev = dev;
		n->can.clock.freq = 8 * MEGA;
		n->can.bittiming_const = &sdkcan_bittiming_const;
		n->can.do_set_mode = sdkcan_set_mode;
		n->can.do_get_berr_counter = sdkcan_get_berr_counter;
		n->can.ctrlmode_supported = CAN_CTRLMODE_LISTENONLY |
					    CAN_CTRLMODE_BERR_REPORTING;
		hrtimer_setup(&n->tx_timer, sdkcan_tx_done, CLOCK_MONOTONIC,
			      HRTIMER_MODE_REL_SOFT);
		spin_lock_bh(&sdkcan_bus_lock);
		sdkcan_nodes[i] = n;
		spin_unlock_bh(&sdkcan_bus_lock);
		ret = register_candev(dev);
		if (ret) {
			spin_lock_bh(&sdkcan_bus_lock);
			sdkcan_nodes[i] = NULL;
			spin_unlock_bh(&sdkcan_bus_lock);
			free_candev(dev);
			goto err;
		}
	}
	pr_info("sdkcan: %u interfaces on one virtual bus\n", ndevs);
	return 0;
err:
	sdkcan_cleanup();
	return ret;
}

static void __exit sdkcan_exit(void)
{
	sdkcan_cleanup();
}

module_init(sdkcan_init);
module_exit(sdkcan_exit);
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("SDK template: CAN controller driver on a virtual bus");
MODULE_LICENSE("GPL");
