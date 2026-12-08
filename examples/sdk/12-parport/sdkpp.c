// SPDX-License-Identifier: GPL-2.0
/*
 * sdkpp.c - SDK template: a parallel-port client driver (parport).
 *
 * The parport layer (drivers/parport/) owns the ports (parport_pc for PC
 * hardware: I/O ports 0x378-0x37a) and shares each port between "pardevices"
 * (lp, ppdev, plip, this driver...): a client must claim the port before
 * touching the lines and release it afterwards; parport arbitrates.
 *
 * The lines of a PC port:
 *   data (8 bits, out)       parport_write_data()
 *   control (out): STROBE, AUTOFD, INIT, SELECT (SELECT_IN)
 *                             parport_write_control() / parport_frob_control()
 *   status (in):  BUSY, ACK, PAPEROUT, SELECT, ERROR
 *                             parport_read_status()
 *
 * This driver gives /dev/sdkpp: each byte written is put on the data lines
 * and latched by a STROBE pulse (the "Centronics compatibility" handshake,
 * bit-banged), and sysfs files show the status and control lines. In the lab
 * QEMU's isa-parallel device writes every strobed byte to a file.
 *
 * Driver model (the only parport client API left in 7.3; the legacy
 * attach() callback is gone): the parport driver's match_port() is called
 * for every port, present and future; it registers a pardevice with
 * parport_register_dev_model(); detach() is called when the port goes away.
 */
#include <linux/delay.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/parport.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

static int port_num;
module_param(port_num, int, 0444);
MODULE_PARM_DESC(port_num, "parport number to attach to (default 0)");
static unsigned int strobe_us = 1;
module_param(strobe_us, uint, 0644);
MODULE_PARM_DESC(strobe_us, "STROBE pulse width in microseconds");

struct sdkpp {
	struct pardevice *pardev;
	struct miscdevice misc;
	struct mutex lock;		/* serializes writers */
	unsigned long bytes;
};

static struct sdkpp *sdkpp_dev;		/* one port; protected by sdkpp_mutex */
static DEFINE_MUTEX(sdkpp_mutex);

/* Put one byte on the lines and latch it with a STROBE pulse. Port claimed. */
static void sdkpp_put_byte(struct parport *port, u8 b)
{
	parport_write_data(port, b);
	udelay(strobe_us);			/* data setup time */
	parport_frob_control(port, PARPORT_CONTROL_STROBE, PARPORT_CONTROL_STROBE);
	udelay(strobe_us);			/* pulse width */
	parport_frob_control(port, PARPORT_CONTROL_STROBE, 0);
}

static ssize_t sdkpp_write(struct file *file, const char __user *ubuf,
			   size_t count, loff_t *ppos)
{
	struct sdkpp *s = container_of(file->private_data, struct sdkpp, misc);
	struct parport *port = s->pardev->port;
	u8 buf[64];
	size_t done = 0, n, i;
	int ret;

	if (mutex_lock_interruptible(&s->lock))
		return -ERESTARTSYS;
	/* Sleeps until the other users (ppdev, lp...) release the port. */
	ret = parport_claim_or_block(s->pardev);
	if (ret < 0)
		goto out;
	/* Printer interface idle state: INIT high (not resetting), SELECT_IN. */
	parport_write_control(port, PARPORT_CONTROL_INIT | PARPORT_CONTROL_SELECT);
	while (done < count) {
		n = min(count - done, sizeof(buf));
		if (copy_from_user(buf, ubuf + done, n)) {
			ret = -EFAULT;
			break;
		}
		for (i = 0; i < n; i++)
			sdkpp_put_byte(port, buf[i]);
		done += n;
		/* Long writes: let other pardevices have the port in between. */
		if (done < count)
			parport_yield_blocking(s->pardev);
	}
	parport_release(s->pardev);
	s->bytes += done;
out:
	mutex_unlock(&s->lock);
	return done ? done : ret;
}

static const struct file_operations sdkpp_fops = {
	.owner = THIS_MODULE,
	.write = sdkpp_write,
	.llseek = noop_llseek,
};

/* sysfs: /sys/class/misc/sdkpp/{status,bytes} */
static ssize_t status_show(struct device *dev, struct device_attribute *attr,
			   char *buf)
{
	struct sdkpp *s = dev_get_drvdata(dev);
	unsigned char st;
	int ret;

	ret = parport_claim_or_block(s->pardev);
	if (ret < 0)
		return ret;
	st = parport_read_status(s->pardev->port);
	parport_release(s->pardev);
	/* BUSY is inverted on the wire: the bit set means "not busy". */
	return sysfs_emit(buf, "0x%02x%s%s%s%s%s\n", st,
			  st & PARPORT_STATUS_BUSY ? " ready" : " busy",
			  st & PARPORT_STATUS_ACK ? " ack" : "",
			  st & PARPORT_STATUS_PAPEROUT ? " paperout" : "",
			  st & PARPORT_STATUS_SELECT ? " select" : "",
			  st & PARPORT_STATUS_ERROR ? "" : " error");
}
static DEVICE_ATTR_RO(status);

static ssize_t bytes_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct sdkpp *s = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%lu\n", READ_ONCE(s->bytes));
}
static DEVICE_ATTR_RO(bytes);

static struct attribute *sdkpp_attrs[] = {
	&dev_attr_status.attr,
	&dev_attr_bytes.attr,
	NULL
};
ATTRIBUTE_GROUPS(sdkpp);

/*
 * preempt(): another pardevice wants the port while we hold it. Return 0 to
 * give it up (we would then have to re-claim), non-zero to refuse. We hold
 * the port only for the duration of one write chunk: refuse.
 */
static int sdkpp_preempt(void *handle)
{
	return 1;
}

/* match_port(): called for each port (existing ones at registration). */
static void sdkpp_attach(struct parport *port)
{
	struct pardev_cb cb = {};
	struct sdkpp *s;
	int ret;

	if (port->number != port_num)
		return;
	mutex_lock(&sdkpp_mutex);
	if (sdkpp_dev)
		goto unlock;
	s = kzalloc_obj(*s);
	if (!s)
		goto unlock;
	mutex_init(&s->lock);
	cb.preempt = sdkpp_preempt;
	cb.private = s;
	s->pardev = parport_register_dev_model(port, "sdkpp", &cb, 0);
	if (!s->pardev) {
		pr_err("sdkpp: cannot register on %s\n", port->name);
		kfree(s);
		goto unlock;
	}
	s->misc.minor = MISC_DYNAMIC_MINOR;
	s->misc.name = "sdkpp";
	s->misc.fops = &sdkpp_fops;
	s->misc.parent = &s->pardev->dev;
	s->misc.groups = sdkpp_groups;
	ret = misc_register(&s->misc);
	if (ret) {
		parport_unregister_device(s->pardev);
		kfree(s);
		goto unlock;
	}
	dev_set_drvdata(s->misc.this_device, s);
	sdkpp_dev = s;
	pr_info("sdkpp: attached to %s (base 0x%lx, modes 0x%x)\n", port->name,
		port->base, port->modes);
unlock:
	mutex_unlock(&sdkpp_mutex);
}

/* detach(): the port disappears (parport_pc unloaded) or we unregister. */
static void sdkpp_detach(struct parport *port)
{
	struct sdkpp *s;

	mutex_lock(&sdkpp_mutex);
	s = sdkpp_dev;
	if (s && s->pardev->port == port) {
		misc_deregister(&s->misc);
		parport_unregister_device(s->pardev);
		kfree(s);
		sdkpp_dev = NULL;
		pr_info("sdkpp: detached from %s\n", port->name);
	}
	mutex_unlock(&sdkpp_mutex);
}

static struct parport_driver sdkpp_driver = {
	.name = "sdkpp",
	.match_port = sdkpp_attach,
	.detach = sdkpp_detach,
};
module_parport_driver(sdkpp_driver);

MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("SDK template: parallel-port client driver with strobe handshake");
MODULE_LICENSE("GPL");
