// SPDX-License-Identifier: GPL-2.0
/*
 * ttyloop.c - a pair of virtual serial ports wired as a null-modem cable:
 * bytes written to /dev/ttyloop0 are received on /dev/ttyloop1 and back.
 *
 * Shows the 7.3 TTY driver model:
 *   tty_driver   (tty_alloc_driver, tty_register_driver): the device class
 *   tty_port     (one per line): open/close/hangup state, the flip buffer
 *   tty_struct   (created on first open, bound by .install)
 * The line discipline (n_tty by default) sits between the tty core and
 * this driver; received bytes enter through tty_insert_flip_string() and
 * tty_flip_buffer_push(), which hands them to the ldisc in a work item.
 */
#include <linux/module.h>
#include <linux/tty.h>
#include <linux/tty_driver.h>
#include <linux/tty_flip.h>
#include <linux/seq_file.h>

#define NR_LINES 2

struct ttyloop {
	struct tty_port port;
	atomic_t tx, rx, dropped;
};

static struct ttyloop lines[NR_LINES];
static struct tty_driver *ttyloop_driver;

static const struct tty_port_operations ttyloop_port_ops = {
	/* No modem lines, no hardware to start: tty_port defaults suffice. */
};

static int ttyloop_install(struct tty_driver *drv, struct tty_struct *tty)
{
	/* Bind tty_struct <-> tty_port and take the driver reference. */
	return tty_port_install(&lines[tty->index].port, drv, tty);
}

static int ttyloop_open(struct tty_struct *tty, struct file *filp)
{
	return tty_port_open(tty->port, tty, filp);
}

static void ttyloop_close(struct tty_struct *tty, struct file *filp)
{
	tty_port_close(tty->port, tty, filp);
}

static void ttyloop_hangup(struct tty_struct *tty)
{
	tty_port_hangup(tty->port);
}

/* Called by the line discipline (n_tty_write, echoes, ...). */
static ssize_t ttyloop_write(struct tty_struct *tty, const u8 *buf, size_t count)
{
	struct ttyloop *me = &lines[tty->index];
	struct ttyloop *peer = &lines[tty->index ^ 1];
	size_t done;

	atomic_add(count, &me->tx);
	if (!tty_port_initialized(&peer->port)) {	/* nobody at the other end */
		atomic_add(count, &peer->dropped);
		return count;
	}
	done = tty_insert_flip_string(&peer->port, buf, count);
	atomic_add(done, &peer->rx);
	if (done < count)
		atomic_add(count - done, &peer->dropped);
	tty_flip_buffer_push(&peer->port);
	return count;
}

static unsigned int ttyloop_write_room(struct tty_struct *tty)
{
	return tty_buffer_space_avail(&lines[tty->index ^ 1].port);
}

static void ttyloop_set_termios(struct tty_struct *tty,
				const struct ktermios *old)
{
	/* A real UART would program its divisor here. */
	pr_debug("ttyloop%d: %u baud, CS%d\n", tty->index,
		 tty_get_baud_rate(tty),
		 tty_get_char_size(tty->termios.c_cflag));
}

/* /proc/tty/driver/ttyloop */
static int ttyloop_proc_show(struct seq_file *m, void *v)
{
	int i;

	seq_puts(m, "ttyloop: null-modem pair\n");
	for (i = 0; i < NR_LINES; i++)
		seq_printf(m, "%d: tx:%d rx:%d dropped:%d%s\n", i,
			   atomic_read(&lines[i].tx), atomic_read(&lines[i].rx),
			   atomic_read(&lines[i].dropped),
			   tty_port_initialized(&lines[i].port) ? " open" : "");
	return 0;
}

static const struct tty_operations ttyloop_ops = {
	.install	= ttyloop_install,
	.open		= ttyloop_open,
	.close		= ttyloop_close,
	.hangup		= ttyloop_hangup,
	.write		= ttyloop_write,
	.write_room	= ttyloop_write_room,
	.set_termios	= ttyloop_set_termios,
	.proc_show	= ttyloop_proc_show,
};

static int __init ttyloop_init(void)
{
	struct tty_driver *drv;
	int i, err;

	/* DYNAMIC_DEV: we create the /dev nodes per port ourselves. */
	drv = tty_alloc_driver(NR_LINES, TTY_DRIVER_REAL_RAW |
				TTY_DRIVER_DYNAMIC_DEV);
	if (IS_ERR(drv))
		return PTR_ERR(drv);
	drv->driver_name = "ttyloop";
	drv->name = "ttyloop";
	drv->major = 0;				/* dynamic major */
	drv->type = TTY_DRIVER_TYPE_SERIAL;
	drv->subtype = SERIAL_TYPE_NORMAL;
	drv->init_termios = tty_std_termios;
	/* Raw by default: with ECHO on both ends the pair would ping-pong. */
	drv->init_termios.c_iflag = 0;
	drv->init_termios.c_oflag = 0;
	drv->init_termios.c_lflag = 0;
	drv->init_termios.c_cflag = B115200 | CS8 | CREAD | CLOCAL;
	drv->init_termios.c_ispeed = drv->init_termios.c_ospeed = 115200;
	tty_set_operations(drv, &ttyloop_ops);

	for (i = 0; i < NR_LINES; i++) {
		tty_port_init(&lines[i].port);
		lines[i].port.ops = &ttyloop_port_ops;
	}
	err = tty_register_driver(drv);
	if (err)
		goto out_ports;
	for (i = 0; i < NR_LINES; i++) {
		struct device *d = tty_port_register_device(&lines[i].port,
							    drv, i, NULL);
		if (IS_ERR(d)) {
			err = PTR_ERR(d);
			goto out_devs;
		}
	}
	ttyloop_driver = drv;
	pr_info("ttyloop: major %d, %d lines\n", drv->major, NR_LINES);
	return 0;

out_devs:
	while (--i >= 0)
		tty_unregister_device(drv, i);
	tty_unregister_driver(drv);
out_ports:
	for (i = 0; i < NR_LINES; i++)
		tty_port_destroy(&lines[i].port);
	tty_driver_kref_put(drv);
	return err;
}

static void __exit ttyloop_exit(void)
{
	int i;

	for (i = 0; i < NR_LINES; i++)
		tty_unregister_device(ttyloop_driver, i);
	tty_unregister_driver(ttyloop_driver);
	for (i = 0; i < NR_LINES; i++)
		tty_port_destroy(&lines[i].port);
	tty_driver_kref_put(ttyloop_driver);
}

module_init(ttyloop_init);
module_exit(ttyloop_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Null-modem pair of virtual TTYs");
