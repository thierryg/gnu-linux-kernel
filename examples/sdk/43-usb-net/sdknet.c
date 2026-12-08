// SPDX-License-Identifier: GPL-2.0
/*
 * sdknet - template of a USB network driver (a CDC-ECM host driver written
 * directly on usbcore + netdev, without the usbnet framework).
 *
 * CDC ECM ("Ethernet Control Model") is the simplest USB Ethernet protocol,
 * spoken by the Linux "ecm" gadget function, many modems and docks:
 *   control interface  class 2 (CDC) / subclass 6 (ECM): class-specific
 *                      descriptors (header, union, ethernet: iMACAddress),
 *                      one interrupt IN endpoint for notifications
 *                      (NETWORK_CONNECTION = carrier, SPEED_CHANGE)
 *   data interface     class 10 (CDC data): altsetting 0 has no endpoint
 *                      (link idle), altsetting 1 has bulk IN + bulk OUT;
 *                      every bulk transfer is exactly one Ethernet frame
 *                      (a short packet or a ZLP ends it)
 *   class request      SET_ETHERNET_PACKET_FILTER (promiscuous, multicast...)
 *
 * The driver binds the control interface, claims the data interface,
 * registers a net_device (sdknetN) and moves frames with URBs:
 *   RX: SDKNET_RX_URBS bulk IN URBs always queued, each owning an skb;
 *       completion -> netif_rx() -> refill with a new skb -> resubmit
 *   TX: one URB per skb (skb->data is the transfer buffer: no copy), at most
 *       SDKNET_TX_URBS in flight (netif_stop_queue/netif_wake_queue)
 *   notifications: one interrupt URB, resubmitted from its completion
 *
 * In-tree, cdc_ether.c does this on top of usbnet (drivers/net/usb/usbnet.c),
 * which also brings NAPI-like batching, a bh tasklet, link watch, ethtool...
 * Writing it on raw usbcore shows every moving part; for a real product
 * write a usbnet minidriver (struct driver_info: bind, rx_fixup, tx_fixup).
 */
#include <linux/etherdevice.h>
#include <linux/hex.h>
#include <linux/ethtool.h>
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/usb.h>
#include <linux/usb/cdc.h>
#include <linux/workqueue.h>

#define SDKNET_RX_URBS		8
#define SDKNET_TX_URBS		16
/* RX buffer: a full frame, rounded up to a multiple of wMaxPacketSize (512) */
#define SDKNET_RX_SIZE		1536

static const struct usb_device_id sdknet_ids[] = {
	/* the control interface of the lab's ECM gadget (1209:0003) */
	{ USB_DEVICE_AND_INTERFACE_INFO(0x1209, 0x0003, USB_CLASS_COMM,
					USB_CDC_SUBCLASS_ETHERNET, USB_CDC_PROTO_NONE) },
	{ }
};
MODULE_DEVICE_TABLE(usb, sdknet_ids);

struct sdknet {
	struct net_device	*net;
	struct usb_device	*udev;
	struct usb_interface	*ctrl, *data;	/* data: claimed in probe */
	unsigned int		pipe_in, pipe_out, pipe_int;
	unsigned int		maxpacket;

	struct urb		*int_urb;
	u8			*int_buf;	/* notification buffer */
	unsigned int		int_size;

	struct urb		*rx_urbs[SDKNET_RX_URBS];
	struct usb_anchor	rx_anchor;
	struct usb_anchor	tx_anchor;
	atomic_t		tx_inflight;

	u32			speed_down, speed_up;	/* bit/s, from SPEED_CHANGE */
	u16			packet_filter;
	struct work_struct	filter_work;	/* ndo_set_rx_mode is atomic */
	struct work_struct	tx_reset_work;	/* ndo_tx_timeout is atomic */
	bool			running;	/* ndo_open..ndo_stop */
};

static void sdknet_rx_complete(struct urb *urb);

/* ---------------------------------------------------------------- RX ---- */

/*
 * (Re)submit an RX URB with a fresh skb of SDKNET_RX_SIZE bytes. Called from
 * ndo_open (GFP_KERNEL) and from the RX completion (GFP_ATOMIC).
 */
static int sdknet_rx_submit(struct sdknet *dev, struct urb *urb, gfp_t gfp)
{
	struct sk_buff *skb = urb->context;
	int ret;

	if (!skb) {
		skb = __netdev_alloc_skb_ip_align(dev->net, SDKNET_RX_SIZE, gfp);
		if (!skb)
			return -ENOMEM;
	}
	usb_fill_bulk_urb(urb, dev->udev, dev->pipe_in, skb->data, SDKNET_RX_SIZE,
			  sdknet_rx_complete, skb);
	usb_anchor_urb(urb, &dev->rx_anchor);
	ret = usb_submit_urb(urb, gfp);
	if (ret) {
		usb_unanchor_urb(urb);
		dev_kfree_skb_any(skb);
		urb->context = NULL;
	}
	return ret;
}

/*
 * Bulk IN completion (atomic context): one URB = one Ethernet frame. Hand
 * the skb to the stack and put a new one in the URB; if no memory, drop the
 * frame and reuse its skb, so the RX ring never empties.
 */
static void sdknet_rx_complete(struct urb *urb)
{
	struct sk_buff *skb = urb->context;
	struct net_device *net = skb->dev;
	struct sdknet *dev = netdev_priv(net);

	switch (urb->status) {
	case 0:
		break;
	case -ENOENT:		/* killed: ndo_stop, suspend, disconnect */
	case -ECONNRESET:
	case -ESHUTDOWN:
		dev_kfree_skb_any(skb);
		urb->context = NULL;
		return;
	case -EOVERFLOW:	/* frame larger than the buffer ("babble") */
		DEV_STATS_INC(net, rx_over_errors);
		goto resubmit;
	default:
		/*
		 * -EPROTO, -EILSEQ, -ETIME...: usually the device is being
		 * unplugged; resubmitting would spin. Retire this URB (a
		 * production driver would retry from a delayed work item,
		 * like usbnet's EVENT_RX_HALT/usb_clear_halt() handling).
		 */
		DEV_STATS_INC(net, rx_errors);
		netdev_dbg(net, "RX URB status %d, retired\n", urb->status);
		dev_kfree_skb_any(skb);
		urb->context = NULL;
		return;
	}

	if (urb->actual_length < ETH_HLEN) {
		DEV_STATS_INC(net, rx_length_errors);
		goto resubmit;
	}
	/* new skb for the URB first: if that fails, the frame is dropped */
	urb->context = __netdev_alloc_skb_ip_align(net, SDKNET_RX_SIZE, GFP_ATOMIC);
	if (!urb->context) {
		DEV_STATS_INC(net, rx_dropped);
		urb->context = skb;
		goto resubmit;
	}
	skb_put(skb, urb->actual_length);
	skb->protocol = eth_type_trans(skb, net);
	DEV_STATS_INC(net, rx_packets);
	DEV_STATS_ADD(net, rx_bytes, skb->len);
	netif_rx(skb);

resubmit:
	if (!READ_ONCE(dev->running))
		return;
	if (sdknet_rx_submit(dev, urb, GFP_ATOMIC))
		DEV_STATS_INC(net, rx_fifo_errors);
}

/* ---------------------------------------------------------------- TX ---- */

static void sdknet_tx_complete(struct urb *urb)
{
	struct sk_buff *skb = urb->context;
	struct net_device *net = skb->dev;
	struct sdknet *dev = netdev_priv(net);

	if (urb->status) {
		DEV_STATS_INC(net, tx_errors);
	} else {
		DEV_STATS_INC(net, tx_packets);
		DEV_STATS_ADD(net, tx_bytes, skb->len);
	}
	dev_kfree_skb_any(skb);		/* any context: IRQ or BH */
	if (atomic_dec_return(&dev->tx_inflight) < SDKNET_TX_URBS &&
	    READ_ONCE(dev->running))
		netif_wake_queue(net);
	usb_mark_last_busy(dev->udev);
}

/*
 * ndo_start_xmit(): called by the qdisc layer with BH disabled (atomic).
 * Must consume the skb and return NETDEV_TX_OK (or NETDEV_TX_BUSY without
 * consuming it, discouraged: stop the queue early instead).
 */
static netdev_tx_t sdknet_start_xmit(struct sk_buff *skb, struct net_device *net)
{
	struct sdknet *dev = netdev_priv(net);
	struct urb *urb;

	urb = usb_alloc_urb(0, GFP_ATOMIC);
	if (!urb)
		goto drop;
	/* ECM: the frame as is; URB_ZERO_PACKET ends a frame that is a
	 * multiple of wMaxPacketSize */
	usb_fill_bulk_urb(urb, dev->udev, dev->pipe_out, skb->data, skb->len,
			  sdknet_tx_complete, skb);
	urb->transfer_flags |= URB_ZERO_PACKET;
	usb_anchor_urb(urb, &dev->tx_anchor);
	if (atomic_inc_return(&dev->tx_inflight) >= SDKNET_TX_URBS)
		netif_stop_queue(net);
	if (usb_submit_urb(urb, GFP_ATOMIC)) {
		usb_unanchor_urb(urb);
		usb_free_urb(urb);
		if (atomic_dec_return(&dev->tx_inflight) < SDKNET_TX_URBS)
			netif_wake_queue(net);
		goto drop;
	}
	usb_free_urb(urb);	/* the anchor and the HCD hold references */
	return NETDEV_TX_OK;

drop:
	DEV_STATS_INC(net, tx_dropped);
	dev_kfree_skb_any(skb);
	return NETDEV_TX_OK;
}

/* Cancel the stuck TX URBs (process context: usb_kill_* sleeps). */
static void sdknet_tx_reset_work(struct work_struct *work)
{
	struct sdknet *dev = container_of(work, struct sdknet, tx_reset_work);

	usb_kill_anchored_urbs(&dev->tx_anchor);
	if (READ_ONCE(dev->running))
		netif_wake_queue(dev->net);
}

/*
 * ndo_tx_timeout(): the queue was stopped for watchdog_timeo (atomic
 * context, from the netdev watchdog timer): defer the cleanup.
 */
static void sdknet_tx_timeout(struct net_device *net, unsigned int txqueue)
{
	struct sdknet *dev = netdev_priv(net);

	netdev_warn(net, "TX timeout, %d URBs in flight\n",
		    atomic_read(&dev->tx_inflight));
	schedule_work(&dev->tx_reset_work);
}

/* ------------------------------------------------------- notifications -- */

/*
 * Interrupt IN completion: CDC notifications. The URB is resubmitted here,
 * which keeps exactly one notification request queued while the link is up.
 */
static void sdknet_int_complete(struct urb *urb)
{
	struct sdknet *dev = urb->context;
	struct usb_cdc_notification *n = (void *)dev->int_buf;
	__le32 *speeds = (__le32 *)(n + 1);

	switch (urb->status) {
	case 0:
		break;
	case -ENOENT:
	case -ECONNRESET:
	case -ESHUTDOWN:
		return;
	case -EPROTO:		/* the device is probably being unplugged */
	case -EILSEQ:
	case -ETIME:
		netdev_dbg(dev->net, "notification URB status %d, stopped\n",
			   urb->status);
		return;
	default:
		netdev_dbg(dev->net, "notification URB status %d\n", urb->status);
		goto resubmit;
	}
	if (urb->actual_length < sizeof(*n))
		goto resubmit;
	switch (n->bNotificationType) {
	case USB_CDC_NOTIFY_NETWORK_CONNECTION:
		netdev_info(dev->net, "CDC: carrier %s\n", n->wValue ? "on" : "off");
		if (n->wValue)
			netif_carrier_on(dev->net);
		else
			netif_carrier_off(dev->net);
		break;
	case USB_CDC_NOTIFY_SPEED_CHANGE:
		if (urb->actual_length < sizeof(*n) + 8)
			break;
		dev->speed_down = le32_to_cpu(speeds[0]);
		dev->speed_up = le32_to_cpu(speeds[1]);
		netdev_info(dev->net, "CDC: speed %u/%u Mbit/s (down/up)\n",
			    dev->speed_down / 1000000, dev->speed_up / 1000000);
		break;
	default:
		netdev_dbg(dev->net, "CDC: notification 0x%02x\n", n->bNotificationType);
	}
resubmit:
	if (READ_ONCE(dev->running) && usb_submit_urb(urb, GFP_ATOMIC))
		netdev_err(dev->net, "cannot resubmit the notification URB\n");
}

/* ------------------------------------------------------------ filter ---- */

/* SET_ETHERNET_PACKET_FILTER, from process context (usb_control_msg sleeps). */
static void sdknet_filter_work(struct work_struct *work)
{
	struct sdknet *dev = container_of(work, struct sdknet, filter_work);
	int ret;

	ret = usb_control_msg(dev->udev, usb_sndctrlpipe(dev->udev, 0),
			      USB_CDC_SET_ETHERNET_PACKET_FILTER,
			      USB_TYPE_CLASS | USB_RECIP_INTERFACE,
			      READ_ONCE(dev->packet_filter),
			      dev->ctrl->cur_altsetting->desc.bInterfaceNumber,
			      NULL, 0, USB_CTRL_SET_TIMEOUT);
	if (ret < 0)
		netdev_warn(dev->net, "SET_ETHERNET_PACKET_FILTER: %d\n", ret);
	else
		netdev_dbg(dev->net, "packet filter 0x%02x\n",
			   READ_ONCE(dev->packet_filter));
}

/* ndo_set_rx_mode(): atomic (netif_addr_lock held): defer to a work item. */
static void sdknet_set_rx_mode(struct net_device *net)
{
	struct sdknet *dev = netdev_priv(net);
	u16 f = USB_CDC_PACKET_TYPE_DIRECTED | USB_CDC_PACKET_TYPE_BROADCAST;

	if (net->flags & IFF_PROMISC)
		f |= USB_CDC_PACKET_TYPE_PROMISCUOUS;
	if (net->flags & IFF_ALLMULTI || !netdev_mc_empty(net))
		f |= USB_CDC_PACKET_TYPE_ALL_MULTICAST;
	WRITE_ONCE(dev->packet_filter, f);
	schedule_work(&dev->filter_work);
}

/* --------------------------------------------------------- open/stop ---- */

static void sdknet_stop_io(struct sdknet *dev)
{
	WRITE_ONCE(dev->running, false);
	usb_kill_urb(dev->int_urb);
	usb_kill_anchored_urbs(&dev->rx_anchor);
	usb_kill_anchored_urbs(&dev->tx_anchor);
}

static int sdknet_start_io(struct sdknet *dev, gfp_t gfp)
{
	int i, ret;

	WRITE_ONCE(dev->running, true);
	ret = usb_submit_urb(dev->int_urb, gfp);
	if (ret)
		goto err;
	for (i = 0; i < SDKNET_RX_URBS; i++) {
		ret = sdknet_rx_submit(dev, dev->rx_urbs[i], gfp);
		if (ret)
			goto err;
	}
	return 0;
err:
	sdknet_stop_io(dev);
	return ret;
}

/*
 * ndo_open(): "ip link set sdknet0 up" (process context, RTNL held).
 * Wake the device, select data altsetting 1 (this is what makes the ECM
 * device enable its data endpoints and send NETWORK_CONNECTION), start the
 * URBs.
 */
static int sdknet_open(struct net_device *net)
{
	struct sdknet *dev = netdev_priv(net);
	int ret;

	ret = usb_autopm_get_interface(dev->ctrl);
	if (ret)
		return ret;
	ret = usb_set_interface(dev->udev,
				dev->data->cur_altsetting->desc.bInterfaceNumber, 1);
	if (ret) {
		netdev_err(net, "set data altsetting 1: %d\n", ret);
		goto err_pm;
	}
	netif_carrier_off(net);		/* until NETWORK_CONNECTION says so */
	ret = sdknet_start_io(dev, GFP_KERNEL);
	if (ret)
		goto err_alt;
	sdknet_set_rx_mode(net);
	netif_start_queue(net);
	return 0;

err_alt:
	usb_set_interface(dev->udev, dev->data->cur_altsetting->desc.bInterfaceNumber, 0);
err_pm:
	usb_autopm_put_interface(dev->ctrl);
	return ret;
}

/* ndo_stop(): "ip link set down", and unregister_netdev() on disconnect. */
static int sdknet_stop(struct net_device *net)
{
	struct sdknet *dev = netdev_priv(net);

	netif_stop_queue(net);
	sdknet_stop_io(dev);
	cancel_work_sync(&dev->filter_work);
	cancel_work_sync(&dev->tx_reset_work);
	/* the device may already be gone: errors are expected then */
	usb_set_interface(dev->udev, dev->data->cur_altsetting->desc.bInterfaceNumber, 0);
	usb_autopm_put_interface(dev->ctrl);
	return 0;
}

static const struct net_device_ops sdknet_netdev_ops = {
	.ndo_open		= sdknet_open,
	.ndo_stop		= sdknet_stop,
	.ndo_start_xmit		= sdknet_start_xmit,
	.ndo_tx_timeout		= sdknet_tx_timeout,
	.ndo_set_rx_mode	= sdknet_set_rx_mode,
	.ndo_set_mac_address	= eth_mac_addr,
	.ndo_validate_addr	= eth_validate_addr,
};

/* ------------------------------------------------------------ ethtool --- */

static void sdknet_get_drvinfo(struct net_device *net, struct ethtool_drvinfo *info)
{
	struct sdknet *dev = netdev_priv(net);

	strscpy(info->driver, KBUILD_MODNAME, sizeof(info->driver));
	usb_make_path(dev->udev, info->bus_info, sizeof(info->bus_info));
}

static int sdknet_get_link_ksettings(struct net_device *net,
				     struct ethtool_link_ksettings *cmd)
{
	struct sdknet *dev = netdev_priv(net);

	ethtool_link_ksettings_zero_link_mode(cmd, supported);
	cmd->base.speed = dev->speed_down ? dev->speed_down / 1000000 : SPEED_UNKNOWN;
	cmd->base.duplex = DUPLEX_FULL;
	cmd->base.port = PORT_OTHER;
	cmd->base.autoneg = AUTONEG_DISABLE;
	return 0;
}

static const struct ethtool_ops sdknet_ethtool_ops = {
	.get_drvinfo		= sdknet_get_drvinfo,
	.get_link		= ethtool_op_get_link,
	.get_link_ksettings	= sdknet_get_link_ksettings,
};

/* -------------------------------------------------------- probe/remove -- */

/* Read the MAC address from the iMACAddress string ("0211223344AA"). */
static int sdknet_get_mac(struct sdknet *dev, u8 imac)
{
	u8 mac[ETH_ALEN];
	char str[16];
	int ret;

	ret = usb_string(dev->udev, imac, str, sizeof(str));
	if (ret != 12)
		return ret < 0 ? ret : -EINVAL;
	ret = hex2bin(mac, str, ETH_ALEN);
	if (ret || !is_valid_ether_addr(mac))
		return -EINVAL;
	eth_hw_addr_set(dev->net, mac);
	return 0;
}

static struct usb_driver sdknet_driver;

static void sdknet_free_urbs(struct sdknet *dev)
{
	int i;

	for (i = 0; i < SDKNET_RX_URBS; i++)
		usb_free_urb(dev->rx_urbs[i]);
	usb_free_urb(dev->int_urb);
	kfree(dev->int_buf);
}

/*
 * probe(): called for the control interface (the ID table matches only it).
 * Parse the CDC descriptors, claim the data interface, find the endpoints,
 * allocate the URBs, register the net_device.
 */
static int sdknet_probe(struct usb_interface *intf, const struct usb_device_id *id)
{
	struct usb_device *udev = interface_to_usbdev(intf);
	struct usb_endpoint_descriptor *ep_int, *ep_in, *ep_out;
	struct usb_host_interface *data_alt;
	struct usb_cdc_parsed_header hdr;
	struct usb_interface *data;
	struct net_device *net;
	struct sdknet *dev;
	int i, ret;

	/* CDC functional descriptors live in the "extra" bytes of the altsetting */
	cdc_parse_cdc_header(&hdr, intf, intf->altsetting->extra,
			     intf->altsetting->extralen);
	if (!hdr.usb_cdc_union_desc || !hdr.usb_cdc_ether_desc) {
		dev_err(&intf->dev, "missing CDC union/ethernet descriptor\n");
		return -ENODEV;
	}
	data = usb_ifnum_to_if(udev, hdr.usb_cdc_union_desc->bSlaveInterface0);
	if (!data || data == intf)
		return -ENODEV;
	data_alt = usb_altnum_to_altsetting(data, 1);
	if (!data_alt ||
	    usb_find_common_endpoints(data_alt, &ep_in, &ep_out, NULL, NULL) ||
	    usb_find_int_in_endpoint(intf->cur_altsetting, &ep_int)) {
		dev_err(&intf->dev, "unexpected endpoint layout\n");
		return -ENODEV;
	}

	net = alloc_netdev(sizeof(*dev), "sdknet%d", NET_NAME_ENUM, ether_setup);
	if (!net)
		return -ENOMEM;
	dev = netdev_priv(net);
	dev->net = net;
	dev->udev = udev;
	dev->ctrl = intf;
	dev->data = data;
	dev->pipe_in = usb_rcvbulkpipe(udev, usb_endpoint_num(ep_in));
	dev->pipe_out = usb_sndbulkpipe(udev, usb_endpoint_num(ep_out));
	dev->pipe_int = usb_rcvintpipe(udev, usb_endpoint_num(ep_int));
	dev->maxpacket = usb_endpoint_maxp(ep_out);
	init_usb_anchor(&dev->rx_anchor);
	init_usb_anchor(&dev->tx_anchor);
	INIT_WORK(&dev->filter_work, sdknet_filter_work);
	INIT_WORK(&dev->tx_reset_work, sdknet_tx_reset_work);

	ret = sdknet_get_mac(dev, hdr.usb_cdc_ether_desc->iMACAddress);
	if (ret) {
		dev_warn(&intf->dev, "no valid MAC address (%d), using a random one\n",
			 ret);
		eth_hw_addr_random(net);
	}

	ret = -ENOMEM;
	dev->int_size = usb_endpoint_maxp(ep_int);
	dev->int_buf = kmalloc(dev->int_size, GFP_KERNEL);
	dev->int_urb = usb_alloc_urb(0, GFP_KERNEL);
	if (!dev->int_buf || !dev->int_urb)
		goto err_free;
	usb_fill_int_urb(dev->int_urb, udev, dev->pipe_int, dev->int_buf, dev->int_size,
			 sdknet_int_complete, dev, ep_int->bInterval);
	for (i = 0; i < SDKNET_RX_URBS; i++) {
		dev->rx_urbs[i] = usb_alloc_urb(0, GFP_KERNEL);
		if (!dev->rx_urbs[i])
			goto err_free;
	}

	/* The data interface is ours too: no other driver may bind it. */
	ret = usb_driver_claim_interface(&sdknet_driver, data, dev);
	if (ret)
		goto err_free;
	usb_set_intfdata(intf, dev);

	net->netdev_ops = &sdknet_netdev_ops;
	net->ethtool_ops = &sdknet_ethtool_ops;
	net->watchdog_timeo = 5 * HZ;
	net->max_mtu = le16_to_cpu(hdr.usb_cdc_ether_desc->wMaxSegmentSize) - ETH_HLEN;
	if (net->max_mtu > ETH_DATA_LEN || net->max_mtu < ETH_MIN_MTU)
		net->max_mtu = ETH_DATA_LEN;
	SET_NETDEV_DEV(net, &intf->dev);	/* sysfs: .../1-1:1.0/net/sdknet0 */
	netif_carrier_off(net);
	ret = register_netdev(net);
	if (ret)
		goto err_release;
	netdev_info(net, "CDC ECM device %s, MAC %pM, data interface %d\n",
		    dev_name(&intf->dev), net->dev_addr,
		    data->cur_altsetting->desc.bInterfaceNumber);
	return 0;

err_release:
	usb_set_intfdata(intf, NULL);
	usb_set_intfdata(data, NULL);
	usb_driver_release_interface(&sdknet_driver, data);
err_free:
	sdknet_free_urbs(dev);
	free_netdev(net);
	return ret;
}

/*
 * disconnect(): called for BOTH interfaces (the claimed data interface is
 * unbound too). The first call tears everything down, the second one finds
 * no driver data and returns.
 */
static void sdknet_disconnect(struct usb_interface *intf)
{
	struct sdknet *dev = usb_get_intfdata(intf);
	struct usb_interface *other;

	if (!dev)
		return;
	other = intf == dev->ctrl ? dev->data : dev->ctrl;
	usb_set_intfdata(dev->ctrl, NULL);
	usb_set_intfdata(dev->data, NULL);

	unregister_netdev(dev->net);	/* calls ndo_stop if up: URBs killed */
	if (other == dev->data)
		usb_driver_release_interface(&sdknet_driver, other);
	sdknet_free_urbs(dev);
	free_netdev(dev->net);
}

/*
 * suspend(): the interface is suspended (system sleep or autosuspend when
 * the netdev is down). Stop the queue and the URBs; resume restarts them.
 * Only the control interface carries the state; the data interface (also
 * bound to us) gets the same calls and is ignored.
 */
static int sdknet_suspend(struct usb_interface *intf, pm_message_t message)
{
	struct sdknet *dev = usb_get_intfdata(intf);

	if (!dev || intf != dev->ctrl || !netif_running(dev->net))
		return 0;
	netif_device_detach(dev->net);
	sdknet_stop_io(dev);
	return 0;
}

static int sdknet_resume(struct usb_interface *intf)
{
	struct sdknet *dev = usb_get_intfdata(intf);
	int ret;

	if (!dev || intf != dev->ctrl || !netif_running(dev->net))
		return 0;
	ret = sdknet_start_io(dev, GFP_NOIO);	/* NOIO: resume path */
	netif_device_attach(dev->net);
	return ret;
}

static struct usb_driver sdknet_driver = {
	.name			= "sdknet",
	.id_table		= sdknet_ids,
	.probe			= sdknet_probe,
	.disconnect		= sdknet_disconnect,
	.suspend		= sdknet_suspend,
	.resume			= sdknet_resume,
	.reset_resume		= sdknet_resume,
	.supports_autosuspend	= 1,
	.disable_hub_initiated_lpm = 1,
};
module_usb_driver(sdknet_driver);

MODULE_DESCRIPTION("SDK template: USB network driver (CDC ECM on raw usbcore)");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
