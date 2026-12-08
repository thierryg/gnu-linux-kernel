// SPDX-License-Identifier: GPL-2.0
/*
 * sdkserial - template of a USB-to-serial driver on the usb-serial core.
 *
 * The usb-serial core (drivers/usb/serial/usb-serial.c) does the heavy work:
 * it is the usb_driver that binds the interface, finds the endpoints,
 * allocates the bulk/interrupt URBs and buffers, registers one tty port per
 * serial port (/dev/ttyUSBn) and calls back into a struct usb_serial_driver.
 * The generic helpers (drivers/usb/serial/generic.c) implement the data path:
 * two read URBs always in flight, a kfifo + write URBs for transmission,
 * throttling, wait_until_sent... A driver for a real adapter (FTDI, CP210x,
 * CH341, PL2303) adds the device-specific parts, which this template shows:
 *   attach/release          per-device private data, device initialization
 *   port_probe/port_remove  per-port private data
 *   init_termios/set_termios line settings -> device registers (vendor requests)
 *   dtr_rts/tiocmget/tiocmset modem control lines
 *   process_read_urb        decode the device's receive format (status bytes,
 *                           headers) and push characters to the tty layer
 *   open/close              start/stop the reads, device-side enable
 *
 * Lab device: the configfs "gser" gadget function (generic serial: one
 * vendor-specific interface, bulk IN + bulk OUT, no control requests) on
 * dummy_hcd at 1209:0002. Its peer is /dev/ttyGS0 on the gadget side.
 * Because gser has no vendor requests, the line-control requests are only
 * sent for IDs flagged SDKSERIAL_HAS_LINE_CTRL (a real adapter would set it).
 */
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/tty.h>
#include <linux/tty_flip.h>
#include <linux/usb.h>
#include <linux/usb/serial.h>

/* driver_info flags, per device ID */
#define SDKSERIAL_HAS_LINE_CTRL	BIT(0)	/* device implements the vendor requests */

/* the vendor requests of a hypothetical adapter firmware */
#define SDKSERIAL_REQ_SET_LINE	0x01	/* wValue: baud/100, wIndex: lcr */
#define SDKSERIAL_REQ_SET_MCR	0x02	/* wValue: DTR bit0, RTS bit1 */

static const struct usb_device_id sdkserial_ids[] = {
	/* lab: gadget "gser" function, no vendor requests */
	{ USB_DEVICE_INTERFACE_CLASS(0x1209, 0x0002, USB_CLASS_VENDOR_SPEC) },
	/* a real adapter would be listed like this:
	 * { USB_DEVICE(0xVVVV, 0xPPPP), .driver_info = SDKSERIAL_HAS_LINE_CTRL },
	 */
	{ }
};
MODULE_DEVICE_TABLE(usb, sdkserial_ids);

/* per device (usb_serial) private data */
struct sdkserial {
	unsigned long	flags;		/* driver_info of the matching ID */
};

/* per port private data */
struct sdkserial_port {
	spinlock_t	lock;		/* mcr, baud: tty ops vs. URB callbacks */
	unsigned int	mcr;		/* TIOCM_DTR | TIOCM_RTS as set by the host */
	speed_t		baud;
	unsigned long	rx_bytes;	/* bytes pushed to the tty layer */
	unsigned long	rx_urbs;
	unsigned long	tx_bytes;	/* bytes handed to write URBs */
};

/*
 * Send a vendor control request (process context: usb_control_msg sleeps).
 * usb_control_msg_send() allocates a DMA-safe copy of the data (never pass
 * stack buffers to usb_control_msg()).
 */
static int sdkserial_vendor_out(struct usb_serial_port *port, u8 req, u16 value,
				u16 index)
{
	struct usb_serial *serial = port->serial;
	struct sdkserial *priv = usb_get_serial_data(serial);
	int ret;

	if (!(priv->flags & SDKSERIAL_HAS_LINE_CTRL))
		return 0;
	ret = usb_control_msg_send(serial->dev, 0, req,
				   USB_DIR_OUT | USB_TYPE_VENDOR | USB_RECIP_INTERFACE,
				   value, index, NULL, 0, USB_CTRL_SET_TIMEOUT,
				   GFP_KERNEL);
	if (ret)
		dev_err(&port->dev, "vendor request 0x%02x failed: %d\n", req, ret);
	return ret;
}

/*
 * probe(): early check, before the core allocates the ports. Return 0 to
 * accept the device. Here: refuse interfaces without a bulk pair.
 */
static int sdkserial_probe(struct usb_serial *serial, const struct usb_device_id *id)
{
	struct sdkserial *priv;

	priv = kzalloc(sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;
	priv->flags = id->driver_info;
	usb_set_serial_data(serial, priv);
	return 0;
}

/*
 * attach(): the ports exist (but are not registered yet). Initialize the
 * device here (reset, firmware version query...).
 */
static int sdkserial_attach(struct usb_serial *serial)
{
	dev_info(&serial->interface->dev,
		 "SDK serial adapter, %d port(s), bulk in %zu bytes\n",
		 serial->num_ports, (size_t)serial->port[0]->bulk_in_size);
	return 0;
}

/* release(): the last reference to the usb_serial is gone: free priv. */
static void sdkserial_release(struct usb_serial *serial)
{
	kfree(usb_get_serial_data(serial));
}

/* port_probe(): one call per port, before /dev/ttyUSBn is registered. */
static int sdkserial_port_probe(struct usb_serial_port *port)
{
	struct sdkserial_port *pp;

	pp = kzalloc(sizeof(*pp), GFP_KERNEL);
	if (!pp)
		return -ENOMEM;
	spin_lock_init(&pp->lock);
	usb_set_serial_port_data(port, pp);
	return 0;
}

static void sdkserial_port_remove(struct usb_serial_port *port)
{
	kfree(usb_get_serial_port_data(port));
}

/*
 * init_termios(): default settings of a newly opened tty (the tty core then
 * calls set_termios). 115200 8N1, no flow control.
 */
static void sdkserial_init_termios(struct tty_struct *tty)
{
	tty->termios = tty_std_termios;
	tty->termios.c_cflag = B115200 | CS8 | CREAD | HUPCL | CLOCAL;
	tty->termios.c_ispeed = 115200;
	tty->termios.c_ospeed = 115200;
}

/*
 * set_termios(): tcsetattr()/stty changed the settings (process context,
 * may sleep). Program the device, then write back into tty->termios what
 * the hardware really does (here: 8 data bits only, baud rates 300..3M).
 */
static void sdkserial_set_termios(struct tty_struct *tty, struct usb_serial_port *port,
				  const struct ktermios *old)
{
	struct sdkserial_port *pp = usb_get_serial_port_data(port);
	speed_t baud = tty_get_baud_rate(tty);

	if (old && !tty_termios_hw_change(&tty->termios, old))
		return;
	if (!baud)	/* B0: hang up, keep the old speed */
		baud = old ? tty_termios_baud_rate(old) : 115200;
	baud = clamp_t(speed_t, baud, 300, 3000000);

	/* Unsupported options are reported back by clearing them. */
	tty->termios.c_cflag &= ~(CSIZE | CMSPAR);
	tty->termios.c_cflag |= CS8;
	tty_encode_baud_rate(tty, baud, baud);

	spin_lock_irq(&pp->lock);
	pp->baud = baud;
	spin_unlock_irq(&pp->lock);
	sdkserial_vendor_out(port, SDKSERIAL_REQ_SET_LINE, baud / 100,
			     (C_PARENB(tty) ? 1 : 0) | (C_CSTOPB(tty) ? 2 : 0));
	dev_dbg(&port->dev, "line: %u baud, %s parity, %d stop bit(s), crtscts %s\n",
		baud, C_PARENB(tty) ? (C_PARODD(tty) ? "odd" : "even") : "no",
		C_CSTOPB(tty) ? 2 : 1, C_CRTSCTS(tty) ? "on" : "off");
}

/* Push DTR/RTS to the device. */
static int sdkserial_set_mcr(struct usb_serial_port *port, unsigned int set,
			     unsigned int clear)
{
	struct sdkserial_port *pp = usb_get_serial_port_data(port);
	unsigned int mcr;

	spin_lock_irq(&pp->lock);
	pp->mcr = (pp->mcr | set) & ~clear;
	mcr = pp->mcr;
	spin_unlock_irq(&pp->lock);
	return sdkserial_vendor_out(port, SDKSERIAL_REQ_SET_MCR,
				    (mcr & TIOCM_DTR ? 1 : 0) | (mcr & TIOCM_RTS ? 2 : 0),
				    0);
}

/* dtr_rts(): called by the tty_port code on open (on=1) and final close. */
static void sdkserial_dtr_rts(struct usb_serial_port *port, int on)
{
	if (on)
		sdkserial_set_mcr(port, TIOCM_DTR | TIOCM_RTS, 0);
	else
		sdkserial_set_mcr(port, 0, TIOCM_DTR | TIOCM_RTS);
}

/*
 * tiocmget(): TIOCMGET ioctl. A real adapter reads the modem status (CTS,
 * DSR, RI, CD) from the device or from its interrupt endpoint; the gser
 * function has none, so the inputs are reported asserted.
 */
static int sdkserial_tiocmget(struct tty_struct *tty)
{
	struct usb_serial_port *port = tty->driver_data;
	struct sdkserial_port *pp = usb_get_serial_port_data(port);
	unsigned int mcr;

	spin_lock_irq(&pp->lock);
	mcr = pp->mcr;
	spin_unlock_irq(&pp->lock);
	return mcr | TIOCM_CTS | TIOCM_DSR | TIOCM_CD;
}

static int sdkserial_tiocmset(struct tty_struct *tty, unsigned int set,
			      unsigned int clear)
{
	return sdkserial_set_mcr(tty->driver_data, set & (TIOCM_DTR | TIOCM_RTS),
				 clear & (TIOCM_DTR | TIOCM_RTS));
}

/*
 * open(): the first open of /dev/ttyUSBn. usb_serial_generic_open() submits
 * the read URBs. A real device would also be enabled here (vendor request).
 */
static int sdkserial_open(struct tty_struct *tty, struct usb_serial_port *port)
{
	dev_dbg(&port->dev, "open\n");
	return usb_serial_generic_open(tty, port);
}

/* close(): last close; kills the read and write URBs. */
static void sdkserial_close(struct usb_serial_port *port)
{
	dev_dbg(&port->dev, "close\n");
	usb_serial_generic_close(port);
}

/*
 * process_read_urb(): a read URB completed with data (atomic context; the
 * generic read callback resubmits the URB afterwards). Devices that prefix
 * the data with status bytes (FTDI: 2 bytes per packet with line status)
 * parse them here and pass TTY_PARITY/TTY_FRAME/TTY_BREAK flags; the gser
 * function sends raw data.
 */
static void sdkserial_process_read_urb(struct urb *urb)
{
	struct usb_serial_port *port = urb->context;
	struct sdkserial_port *pp = usb_get_serial_port_data(port);
	unsigned long flags;

	if (!urb->actual_length)
		return;
	tty_insert_flip_string(&port->port, urb->transfer_buffer, urb->actual_length);
	tty_flip_buffer_push(&port->port);

	spin_lock_irqsave(&pp->lock, flags);
	pp->rx_bytes += urb->actual_length;
	pp->rx_urbs++;
	spin_unlock_irqrestore(&pp->lock, flags);
	/* the TIOCGICOUNT counters (icount.rx) are protected by port->lock */
	spin_lock_irqsave(&port->lock, flags);
	port->icount.rx += urb->actual_length;
	spin_unlock_irqrestore(&port->lock, flags);
}

/*
 * prepare_write_buffer(): fill one write URB's buffer from the port's
 * write FIFO (called by usb_serial_generic_write_start(), atomic context,
 * port->lock not held). Devices with a framing (FTDI types with a length
 * header, ...) build it here; gser takes raw bytes, so this is a plain
 * copy of the FIFO under port->lock, as the core's (unexported) default
 * does, plus the counting the generic code does not do (icount.tx is the
 * driver's job).
 */
static int sdkserial_prepare_write_buffer(struct usb_serial_port *port, void *dest,
					  size_t size)
{
	struct sdkserial_port *pp = usb_get_serial_port_data(port);
	unsigned long flags;
	int count;

	spin_lock_irqsave(&port->lock, flags);
	count = kfifo_out(&port->write_fifo, dest, size);
	port->icount.tx += count;
	spin_unlock_irqrestore(&port->lock, flags);

	spin_lock_irqsave(&pp->lock, flags);
	pp->tx_bytes += count;
	spin_unlock_irqrestore(&pp->lock, flags);
	return count;
}

/*
 * suspend()/resume(): the usb-serial core already kills/resubmits the
 * generic URBs (usb_serial_suspend() and usb_serial_generic_resume());
 * save/restore device state here.
 */
static int sdkserial_suspend(struct usb_serial *serial, pm_message_t message)
{
	return 0;
}

/* sysfs on the port device: /sys/bus/usb-serial/devices/ttyUSBn/ */
static ssize_t sdkserial_stats_show(struct device *dev, struct device_attribute *attr,
				    char *buf)
{
	struct usb_serial_port *port = to_usb_serial_port(dev);
	struct sdkserial_port *pp = usb_get_serial_port_data(port);
	unsigned long rx, urbs, tx;
	speed_t baud;
	unsigned int mcr;

	spin_lock_irq(&pp->lock);
	rx = pp->rx_bytes;
	urbs = pp->rx_urbs;
	baud = pp->baud;
	mcr = pp->mcr;
	tx = pp->tx_bytes;
	spin_unlock_irq(&pp->lock);
	return sysfs_emit(buf,
			  "baud %u dtr %d rts %d rx_bytes %lu rx_urbs %lu tx_bytes %lu\n",
			  baud, !!(mcr & TIOCM_DTR), !!(mcr & TIOCM_RTS), rx, urbs, tx);
}
static DEVICE_ATTR_RO(sdkserial_stats);

static struct attribute *sdkserial_attrs[] = {
	&dev_attr_sdkserial_stats.attr,
	NULL
};
ATTRIBUTE_GROUPS(sdkserial);

static struct usb_serial_driver sdkserial_device = {
	.driver = {
		.name		= "sdkserial",
		.dev_groups	= sdkserial_groups,	/* on each port device */
	},
	.description		= "SDK USB serial adapter",
	.id_table		= sdkserial_ids,
	.num_ports		= 1,
	/* the core refuses interfaces with fewer endpoints than this */
	.num_bulk_in		= 1,
	.num_bulk_out		= 1,
	.bulk_in_size		= 512,
	.bulk_out_size		= 512,
	.probe			= sdkserial_probe,
	.attach			= sdkserial_attach,
	.release		= sdkserial_release,
	.port_probe		= sdkserial_port_probe,
	.port_remove		= sdkserial_port_remove,
	.open			= sdkserial_open,
	.close			= sdkserial_close,
	.init_termios		= sdkserial_init_termios,
	.set_termios		= sdkserial_set_termios,
	.dtr_rts		= sdkserial_dtr_rts,
	.tiocmget		= sdkserial_tiocmget,
	.tiocmset		= sdkserial_tiocmset,
	.tiocmiwait		= usb_serial_generic_tiocmiwait,
	.get_icount		= usb_serial_generic_get_icount,
	.process_read_urb	= sdkserial_process_read_urb,
	.prepare_write_buffer	= sdkserial_prepare_write_buffer,
	.suspend		= sdkserial_suspend,
	.resume			= usb_serial_generic_resume,
};

static struct usb_serial_driver *const sdkserial_drivers[] = {
	&sdkserial_device, NULL
};

/*
 * Registers a usb_driver named "sdkserial" (bound to the interface) and the
 * usb_serial_driver (bound to the ports on the usb-serial bus).
 */
module_usb_serial_driver(sdkserial_drivers, sdkserial_ids);

MODULE_DESCRIPTION("SDK template: USB serial driver on the usb-serial core");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
