// SPDX-License-Identifier: GPL-2.0
/*
 * sdkuart.c - SDK template: a UART driver on top of serial_core.
 *
 * serial_core (drivers/tty/serial/serial_core.c) implements the whole TTY
 * side (open/close, termios, the transmit FIFO, modem-control ioctls, flow
 * control, sysrq, console): a UART driver only provides a struct uart_ops
 * that moves bytes and modem lines in and out of the hardware.
 *
 * The "hardware" here is a pair of virtual UARTs joined by a null-modem
 * cable: ttySDK0 <-> ttySDK1, ttySDK2 <-> ttySDK3, ... (TX->RX, RTS->CTS,
 * DTR->DSR+DCD, both ways), or each port looped on itself with loopback=1.
 * A per-port hrtimer plays the shift register: every millisecond it moves as
 * many characters as the configured baud rate allows (baud/10 characters per
 * second for 8N1), so 9600 baud really is slow. Mismatched baud rates on the
 * two ends are delivered as framing errors, a break is delivered as a break,
 * and the data bits (CS5..CS8) are honored.
 *
 * Each port is a platform device: the module creates nports of them (board
 * code), and the driver also binds to device-tree nodes compatible with
 * "example,sdkuart" (11-serdev uses that to hang a serdev device on a port).
 *
 * Locking (the part to get right in any UART driver):
 *   - port->lock (uart_port_lock*): taken by serial_core around most uart_ops
 *     (start_tx, stop_tx, set_mctrl, ...); protects the xmit FIFO and our
 *     per-port fields marked [port lock].
 *   - sdkuart_table_lock: protects sdkuart_table[] (line -> port), so a port
 *     cannot disappear while its peer delivers characters into it.
 *   - Order: table lock -> port lock. A port's own lock is never held while
 *     taking the table lock (the timer copies its TX bytes out first), which
 *     is why modem-line changes are propagated by the timer and not directly
 *     from set_mctrl() (called with the port lock held).
 */
#include <linux/hrtimer.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/property.h>
#include <linux/serial.h>
#include <linux/serial_core.h>
#include <linux/slab.h>
#include <linux/tty.h>
#include <linux/tty_flip.h>

#define SDKUART_MAX		8
#define SDKUART_FIFO		64		/* characters per tick at most */
#define SDKUART_TICK_NS		(NSEC_PER_MSEC)
#define SDKUART_UARTCLK		(16 * 4000000)	/* baud_base = 4 Mbaud */
/*
 * serial_core wants a port type other than PORT_UNKNOWN, otherwise it never
 * calls startup(). Upstream drivers get a number in
 * include/uapi/linux/serial_core.h; 124 is the first unused one in 7.3.
 */
#define PORT_SDKUART		124
#define SDKUART_ST_FE		BIT(0)		/* "status register": framing error */

static unsigned int nports = 2;
module_param(nports, uint, 0444);
MODULE_PARM_DESC(nports, "number of ports created by the module (0..8)");
static bool loopback;
module_param(loopback, bool, 0444);
MODULE_PARM_DESC(loopback, "loop each port on itself instead of pairing them");

struct sdkuart {
	struct uart_port port;
	struct hrtimer timer;
	unsigned int baud;		/* [port lock] current line speed */
	unsigned int data_mask;		/* [port lock] 0x1f..0xff (CS5..CS8) */
	unsigned int credit;		/* [timer only] fractional characters */
	unsigned int mctrl;		/* [port lock] our RTS/DTR outputs */
	unsigned int msr;		/* [port lock] our CTS/DSR/DCD inputs */
	bool tx_on;			/* [port lock] start_tx/stop_tx */
	bool rx_on;			/* [port lock] startup..stop_rx/shutdown */
	bool rx_ignore;			/* [port lock] CREAD cleared */
	bool brk;			/* [port lock] break being sent */
	bool brk_sent;			/* [port lock] break already delivered */
};

static struct uart_driver sdkuart_reg;
static DEFINE_SPINLOCK(sdkuart_table_lock);
static struct sdkuart *sdkuart_table[SDKUART_MAX];

static struct sdkuart *to_sdkuart(struct uart_port *port)
{
	return container_of(port, struct sdkuart, port);
}

/* The other end of the cable (or ourselves in loopback). Table lock held. */
static struct sdkuart *sdkuart_peer(struct sdkuart *s)
{
	return sdkuart_table[loopback ? s->port.line : s->port.line ^ 1];
}

/*
 * Deliver what 's' sends (bytes, break, output lines) into the peer's input.
 * Called from the timer and from shutdown(), with NO port lock held.
 */
static void sdkuart_deliver(struct sdkuart *s, const u8 *buf, unsigned int n,
			    unsigned int baud, unsigned int mctrl, bool brk)
{
	unsigned int msr, delta, i;
	struct tty_port *tport;
	unsigned long flags;
	struct sdkuart *p;
	bool push = false;

	/* Null-modem wiring: RTS -> CTS, DTR -> DSR and DCD. */
	msr = (mctrl & TIOCM_RTS ? TIOCM_CTS : 0) |
	      (mctrl & TIOCM_DTR ? TIOCM_DSR | TIOCM_CAR : 0);

	/* irqsave: also taken from process context (shutdown, probe, remove). */
	spin_lock_irqsave(&sdkuart_table_lock, flags);
	p = sdkuart_peer(s);
	if (!p)				/* cable unplugged: data is lost */
		goto out;
	uart_port_lock(&p->port);
	delta = p->msr ^ msr;
	p->msr = msr;
	if (p->rx_on) {
		tport = &p->port.state->port;
		/*
		 * Modem status change, as an MSR interrupt would report it.
		 * uart_handle_*_change() (port lock held) count the change and
		 * apply CTS flow control / carrier loss; the driver itself wakes
		 * the TIOCMIWAIT sleepers.
		 */
		if (delta & TIOCM_CTS)
			uart_handle_cts_change(&p->port, msr & TIOCM_CTS);
		if (delta & TIOCM_CAR)
			uart_handle_dcd_change(&p->port, msr & TIOCM_CAR);
		if (delta & TIOCM_DSR)
			p->port.icount.dsr++;
		if (delta)
			wake_up_interruptible(&tport->delta_msr_wait);
		if (brk) {
			p->port.icount.brk++;
			if (!uart_handle_break(&p->port))
				uart_insert_char(&p->port, 0, 0, 0, TTY_BREAK);
			push = true;
		}
		if (n && !p->rx_ignore) {
			if (baud != p->baud) {
				/* Wrong speed at one end: the receiver sees garbage. */
				for (i = 0; i < n; i++) {
					p->port.icount.frame++;
					uart_insert_char(&p->port, SDKUART_ST_FE, 0,
							 buf[i] & p->data_mask, TTY_FRAME);
				}
			} else {
				for (i = 0; i < n; i++)
					tty_insert_flip_char(tport, buf[i] & p->data_mask,
							     TTY_NORMAL);
			}
			p->port.icount.rx += n;
			push = true;
		}
	}
	uart_port_unlock(&p->port);
	/* Hand the received bytes to the line discipline (queues a work). */
	if (push)
		tty_flip_buffer_push(&p->port.state->port);
out:
	spin_unlock_irqrestore(&sdkuart_table_lock, flags);
}

/* The "shift register": softirq context (HRTIMER_MODE_REL_SOFT), every 1 ms. */
static enum hrtimer_restart sdkuart_tick(struct hrtimer *t)
{
	struct sdkuart *s = container_of(t, struct sdkuart, timer);
	struct uart_port *port = &s->port;
	unsigned int n = 0, budget, baud, mctrl;
	unsigned long flags;
	bool brk = false;
	u8 buf[SDKUART_FIFO];

	uart_port_lock_irqsave(port, &flags);
	/* baud/10 characters per second (start + 8 data + stop bits). */
	s->credit += s->baud / 10;
	budget = min(s->credit / 1000, (unsigned int)SDKUART_FIFO);
	s->credit = budget == SDKUART_FIFO ? 0 : s->credit % 1000;
	if (port->x_char && budget) {		/* XON/XOFF go first */
		buf[n++] = port->x_char;
		port->icount.tx++;
		port->x_char = 0;
	}
	if (s->tx_on && !uart_tx_stopped(port) && n < budget)
		n += uart_fifo_out(port, buf + n, budget - n);
	/* Wake up writers sleeping in write()/tcdrain() when room is back. */
	if (n && kfifo_len(&port->state->port.xmit_fifo) < WAKEUP_CHARS)
		uart_write_wakeup(port);
	if (s->brk && !s->brk_sent) {
		brk = true;
		s->brk_sent = true;
	}
	baud = s->baud;
	mctrl = s->mctrl;
	uart_port_unlock_irqrestore(port, flags);

	sdkuart_deliver(s, buf, n, baud, mctrl, brk);
	hrtimer_forward_now(t, ns_to_ktime(SDKUART_TICK_NS));
	return HRTIMER_RESTART;
}

/* ---- uart_ops: see Documentation/driver-api/serial/driver.rst ---------- */

/* Is the transmitter completely idle? Port lock NOT held; used by tcdrain. */
static unsigned int sdkuart_tx_empty(struct uart_port *port)
{
	unsigned long flags;
	unsigned int ret;

	uart_port_lock_irqsave(port, &flags);
	ret = kfifo_is_empty(&port->state->port.xmit_fifo) ? TIOCSER_TEMT : 0;
	uart_port_unlock_irqrestore(port, flags);
	return ret;
}

/* Set RTS/DTR/OUT1/OUT2/LOOP. Port lock held, IRQs off: no sleeping. */
static void sdkuart_set_mctrl(struct uart_port *port, unsigned int mctrl)
{
	to_sdkuart(port)->mctrl = mctrl;	/* the timer propagates it */
}

/* Read CTS/DSR/DCD/RI. Port lock held. */
static unsigned int sdkuart_get_mctrl(struct uart_port *port)
{
	return to_sdkuart(port)->msr;
}

/* Stop/start transmitting from the xmit FIFO. Port lock held, IRQs off. */
static void sdkuart_stop_tx(struct uart_port *port)
{
	to_sdkuart(port)->tx_on = false;
}

static void sdkuart_start_tx(struct uart_port *port)
{
	to_sdkuart(port)->tx_on = true;
}

/* Stop receiving (close, or CREAD cleared). Port lock held. */
static void sdkuart_stop_rx(struct uart_port *port)
{
	to_sdkuart(port)->rx_on = false;
}

/* Enable modem-status interrupts: our lines are always "interrupt driven". */
static void sdkuart_enable_ms(struct uart_port *port)
{
}

/* Start/stop sending a break (tcsendbreak, TIOCSBRK). Port lock NOT held. */
static void sdkuart_break_ctl(struct uart_port *port, int break_state)
{
	struct sdkuart *s = to_sdkuart(port);
	unsigned long flags;

	uart_port_lock_irqsave(port, &flags);
	s->brk = break_state != 0;
	if (!s->brk)
		s->brk_sent = false;
	uart_port_unlock_irqrestore(port, flags);
}

/*
 * First open: power up, request the IRQ, enable RX/TX. Process context
 * (port mutex held, port lock not held), may sleep. Return 0 or -errno.
 */
static int sdkuart_startup(struct uart_port *port)
{
	struct sdkuart *s = to_sdkuart(port);
	unsigned long flags;

	uart_port_lock_irqsave(port, &flags);
	s->rx_on = true;
	s->credit = 0;
	uart_port_unlock_irqrestore(port, flags);
	hrtimer_start(&s->timer, ns_to_ktime(SDKUART_TICK_NS), HRTIMER_MODE_REL_SOFT);
	return 0;
}

/* Last close: the reverse. Process context, may sleep. */
static void sdkuart_shutdown(struct uart_port *port)
{
	struct sdkuart *s = to_sdkuart(port);
	unsigned long flags;

	hrtimer_cancel(&s->timer);
	uart_port_lock_irqsave(port, &flags);
	s->rx_on = false;
	s->tx_on = false;
	uart_port_unlock_irqrestore(port, flags);
	/* Our outputs fall when the port is closed (HUPCL already cleared them). */
	sdkuart_deliver(s, NULL, 0, 0, 0, false);
}

/*
 * Apply termios: speed, character size, parity, stop bits, CREAD... Process
 * context, port lock not held on entry. uart_get_baud_rate() clamps the speed
 * to what the hardware supports and writes the real one back into termios;
 * uart_update_timeout() updates the FIFO drain timeout used by tcdrain().
 */
static void sdkuart_set_termios(struct uart_port *port, struct ktermios *new,
				const struct ktermios *old)
{
	struct sdkuart *s = to_sdkuart(port);
	unsigned int baud, mask;
	unsigned long flags;

	baud = uart_get_baud_rate(port, new, old, 50, 4000000);
	switch (new->c_cflag & CSIZE) {
	case CS5:
		mask = 0x1f;
		break;
	case CS6:
		mask = 0x3f;
		break;
	case CS7:
		mask = 0x7f;
		break;
	default:
		mask = 0xff;
		break;
	}
	/* No parity generator: report what we really do (CMSPAR unsupported). */
	new->c_cflag &= ~CMSPAR;

	uart_port_lock_irqsave(port, &flags);
	s->baud = baud;
	s->data_mask = mask;
	uart_update_timeout(port, new->c_cflag, baud);
	/* What to ignore: framing errors with IGNPAR, everything without CREAD. */
	port->ignore_status_mask = (new->c_iflag & IGNPAR) ? SDKUART_ST_FE : 0;
	s->rx_ignore = !(new->c_cflag & CREAD);
	uart_port_unlock_irqrestore(port, flags);
}

/* Power state (UART_PM_STATE_ON/OFF) around open/close and suspend. */
static void sdkuart_pm(struct uart_port *port, unsigned int state,
		       unsigned int oldstate)
{
	dev_dbg(port->dev, "line %u: pm %u -> %u\n", port->line, oldstate, state);
}

static const char *sdkuart_type(struct uart_port *port)
{
	return port->type == PORT_SDKUART ? "SDKUART" : NULL;
}

/* I/O regions: none here; a real driver does request_mem_region() + ioremap. */
static void sdkuart_release_port(struct uart_port *port)
{
}

static int sdkuart_request_port(struct uart_port *port)
{
	return 0;
}

/* Autoconfiguration at registration (UPF_BOOT_AUTOCONF): set the type. */
static void sdkuart_config_port(struct uart_port *port, int flags)
{
	if (flags & UART_CONFIG_TYPE)
		port->type = PORT_SDKUART;
}

/* TIOCSSERIAL (setserial): refuse changes the hardware cannot do. */
static int sdkuart_verify_port(struct uart_port *port, struct serial_struct *ser)
{
	if (ser->type != PORT_UNKNOWN && ser->type != PORT_SDKUART)
		return -EINVAL;
	if (ser->irq != port->irq || ser->baud_base < 9600)
		return -EINVAL;
	return 0;
}

static const struct uart_ops sdkuart_ops = {
	.tx_empty = sdkuart_tx_empty,
	.set_mctrl = sdkuart_set_mctrl,
	.get_mctrl = sdkuart_get_mctrl,
	.stop_tx = sdkuart_stop_tx,
	.start_tx = sdkuart_start_tx,
	.stop_rx = sdkuart_stop_rx,
	.enable_ms = sdkuart_enable_ms,
	.break_ctl = sdkuart_break_ctl,
	.startup = sdkuart_startup,
	.shutdown = sdkuart_shutdown,
	.set_termios = sdkuart_set_termios,
	.pm = sdkuart_pm,
	.type = sdkuart_type,
	.release_port = sdkuart_release_port,
	.request_port = sdkuart_request_port,
	.config_port = sdkuart_config_port,
	.verify_port = sdkuart_verify_port,
};

static struct uart_driver sdkuart_reg = {
	.owner = THIS_MODULE,
	.driver_name = "sdkuart",
	.dev_name = "ttySDK",		/* /dev/ttySDK0 ... */
	.major = 0,			/* dynamic; 4/64 belongs to 8250 */
	.minor = 0,
	.nr = SDKUART_MAX,
};

/* ---- platform driver: one device = one port ------------------------------ */

static ssize_t peer_show(struct device *dev, struct device_attribute *attr,
			 char *buf)
{
	struct sdkuart *s = dev_get_drvdata(dev);
	unsigned int line = s->port.line;

	return sysfs_emit(buf, "ttySDK%u\n", loopback ? line : line ^ 1);
}
static DEVICE_ATTR_RO(peer);

static struct attribute *sdkuart_attrs[] = {
	&dev_attr_peer.attr,
	NULL
};
ATTRIBUTE_GROUPS(sdkuart);

static int sdkuart_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct sdkuart *s;
	u32 line;
	int ret;

	/* Line number: "line" property (DT/swnode), else the device id. */
	if (device_property_read_u32(dev, "line", &line))
		line = pdev->id;
	if (line >= SDKUART_MAX)
		return dev_err_probe(dev, -EINVAL, "bad line %d\n", (int)line);

	s = devm_kzalloc(dev, sizeof(*s), GFP_KERNEL);
	if (!s)
		return -ENOMEM;
	hrtimer_setup(&s->timer, sdkuart_tick, CLOCK_MONOTONIC, HRTIMER_MODE_REL_SOFT);
	s->baud = 9600;
	s->data_mask = 0xff;

	s->port.dev = dev;
	s->port.line = line;
	s->port.ops = &sdkuart_ops;
	s->port.iotype = UPIO_BUS;	/* no MMIO/port I/O to check for */
	s->port.flags = UPF_BOOT_AUTOCONF;
	s->port.uartclk = SDKUART_UARTCLK;
	s->port.fifosize = SDKUART_FIFO;
	platform_set_drvdata(pdev, s);

	ret = uart_add_one_port(&sdkuart_reg, &s->port);
	if (ret)
		return dev_err_probe(dev, ret, "cannot add line %u\n", line);

	spin_lock_irq(&sdkuart_table_lock);
	sdkuart_table[line] = s;
	spin_unlock_irq(&sdkuart_table_lock);
	dev_info(dev, "ttySDK%u, %s\n", line,
		 loopback ? "loopback" : "null-modem pair");
	return 0;
}

static void sdkuart_remove(struct platform_device *pdev)
{
	struct sdkuart *s = platform_get_drvdata(pdev);

	/* Unplug the cable first: the peer's timer no longer finds us. */
	spin_lock_irq(&sdkuart_table_lock);
	sdkuart_table[s->port.line] = NULL;
	spin_unlock_irq(&sdkuart_table_lock);
	/* Hangs up open files, calls shutdown(), removes /dev/ttySDKn. */
	uart_remove_one_port(&sdkuart_reg, &s->port);
}

/* System sleep: serial_core saves the state, calls shutdown/startup/pm(). */
static int sdkuart_suspend(struct device *dev)
{
	struct sdkuart *s = dev_get_drvdata(dev);

	return uart_suspend_port(&sdkuart_reg, &s->port);
}

static int sdkuart_resume(struct device *dev)
{
	struct sdkuart *s = dev_get_drvdata(dev);

	return uart_resume_port(&sdkuart_reg, &s->port);
}

static DEFINE_SIMPLE_DEV_PM_OPS(sdkuart_pm_ops, sdkuart_suspend, sdkuart_resume);

static const struct of_device_id sdkuart_of_match[] = {
	{ .compatible = "example,sdkuart" },
	{ }
};
MODULE_DEVICE_TABLE(of, sdkuart_of_match);

static const struct platform_device_id sdkuart_id_table[] = {
	{ "sdkuart" },
	{ }
};
MODULE_DEVICE_TABLE(platform, sdkuart_id_table);

static struct platform_driver sdkuart_driver = {
	.probe = sdkuart_probe,
	.remove = sdkuart_remove,
	.id_table = sdkuart_id_table,
	.driver = {
		.name = "sdkuart",
		.of_match_table = sdkuart_of_match,
		.dev_groups = sdkuart_groups,
		.pm = pm_sleep_ptr(&sdkuart_pm_ops),
	},
};

static struct platform_device *sdkuart_pdevs[SDKUART_MAX];

static void sdkuart_destroy_devices(void)
{
	int i;

	for (i = 0; i < SDKUART_MAX; i++) {
		platform_device_unregister(sdkuart_pdevs[i]);	/* NULL is ok */
		sdkuart_pdevs[i] = NULL;
	}
}

static int __init sdkuart_init(void)
{
	int i, ret;

	if (nports > SDKUART_MAX)
		return -EINVAL;
	/* Order: the TTY driver, then the platform driver, then the devices. */
	ret = uart_register_driver(&sdkuart_reg);
	if (ret)
		return ret;
	/* Convenient defaults for a virtual cable: 115200 8N1, no carrier wait. */
	sdkuart_reg.tty_driver->init_termios.c_cflag =
		B115200 | CS8 | CREAD | HUPCL | CLOCAL;
	sdkuart_reg.tty_driver->init_termios.c_ispeed = 115200;
	sdkuart_reg.tty_driver->init_termios.c_ospeed = 115200;

	ret = platform_driver_register(&sdkuart_driver);
	if (ret)
		goto err_uart;
	for (i = 0; i < nports; i++) {
		sdkuart_pdevs[i] = platform_device_register_simple("sdkuart", i, NULL, 0);
		if (IS_ERR(sdkuart_pdevs[i])) {
			ret = PTR_ERR(sdkuart_pdevs[i]);
			sdkuart_pdevs[i] = NULL;
			goto err_dev;
		}
	}
	return 0;
err_dev:
	sdkuart_destroy_devices();
	platform_driver_unregister(&sdkuart_driver);
err_uart:
	uart_unregister_driver(&sdkuart_reg);
	return ret;
}

static void __exit sdkuart_exit(void)
{
	sdkuart_destroy_devices();
	platform_driver_unregister(&sdkuart_driver);
	uart_unregister_driver(&sdkuart_reg);
}

module_init(sdkuart_init);
module_exit(sdkuart_exit);
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("SDK template: virtual null-modem UART pair on serial_core");
MODULE_LICENSE("GPL");
