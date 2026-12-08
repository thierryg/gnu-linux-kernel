// SPDX-License-Identifier: GPL-2.0
/*
 * lbusb.c - host-side USB driver for a "Loopback" gadget function.
 *
 * In the lab the device is not real hardware: dummy_hcd provides a virtual
 * host controller wired to a virtual device controller, and a configfs gadget
 * with the Loopback function (usb_f_ss_lb) runs on the device side. Whatever
 * the host sends on the bulk OUT endpoint comes back on the bulk IN endpoint.
 *
 * The driver binds to the interface by VID:PID, finds its bulk endpoints,
 * and exposes /dev/lbusbN through usb_register_dev() (major 180, "usbmisc"):
 *   write() -> an URB submitted asynchronously, completion in IRQ context
 *   read()  -> usb_bulk_msg(), the synchronous wrapper around the same URBs
 */
#include <linux/module.h>
#include <linux/usb.h>
#include <linux/slab.h>
#include <linux/kref.h>
#include <linux/mutex.h>
#include <linux/uaccess.h>
#include <linux/completion.h>

#define LB_VID		0x1d6b	/* Linux Foundation */
#define LB_PID		0x0104	/* Multifunction Composite Gadget */
#define LB_MINOR_BASE	192
#define LB_BUFSIZE	4096	/* = the gadget's bulk_buflen */
#define LB_TIMEOUT_MS	2000

struct lbusb {
	struct usb_device *udev;
	struct usb_interface *intf;	/* NULL once disconnected */
	struct mutex io_mutex;		/* serializes I/O vs. disconnect */
	struct kref kref;
	u8 ep_in, ep_out;
	u16 maxp_out;
	u8 *in_buf;
};

static struct usb_driver lbusb_driver;

static void lbusb_free(struct kref *kref)
{
	struct lbusb *lb = container_of(kref, struct lbusb, kref);

	usb_put_dev(lb->udev);
	kfree(lb->in_buf);
	kfree(lb);
}

static int lbusb_open(struct inode *inode, struct file *file)
{
	struct usb_interface *intf;
	struct lbusb *lb;

	intf = usb_find_interface(&lbusb_driver, iminor(inode));
	if (!intf)
		return -ENODEV;
	lb = usb_get_intfdata(intf);
	if (!lb)
		return -ENODEV;
	kref_get(&lb->kref);
	file->private_data = lb;
	return stream_open(inode, file);
}

static int lbusb_release(struct inode *inode, struct file *file)
{
	struct lbusb *lb = file->private_data;

	kref_put(&lb->kref, lbusb_free);
	return 0;
}

static ssize_t lbusb_read(struct file *file, char __user *buf, size_t len,
			  loff_t *ppos)
{
	struct lbusb *lb = file->private_data;
	int actual = 0, err;

	guard(mutex)(&lb->io_mutex);
	if (!lb->intf)
		return -ENODEV;
	/* Ask for a full buffer: a short packet (or a ZLP) ends the transfer. */
	err = usb_bulk_msg(lb->udev, usb_rcvbulkpipe(lb->udev, lb->ep_in),
			   lb->in_buf, LB_BUFSIZE, &actual, LB_TIMEOUT_MS);
	if (err)
		return err;
	actual = min_t(size_t, actual, len);
	if (copy_to_user(buf, lb->in_buf, actual))
		return -EFAULT;
	return actual;
}

/* Completion handler: atomic context (the HCD's interrupt/BH path). */
static void lbusb_write_done(struct urb *urb)
{
	struct completion *done = urb->context;

	if (urb->status && urb->status != -ENOENT && urb->status != -ECONNRESET &&
	    urb->status != -ESHUTDOWN)
		dev_err(&urb->dev->dev, "bulk OUT failed: %d\n", urb->status);
	complete(done);
}

static ssize_t lbusb_write(struct file *file, const char __user *ubuf,
			   size_t len, loff_t *ppos)
{
	struct lbusb *lb = file->private_data;
	DECLARE_COMPLETION_ONSTACK(done);
	struct urb *urb;
	void *buf;
	ssize_t ret;

	len = min_t(size_t, len, LB_BUFSIZE);
	if (!len)
		return 0;
	buf = memdup_user(ubuf, len);
	if (IS_ERR(buf))
		return PTR_ERR(buf);

	guard(mutex)(&lb->io_mutex);
	if (!lb->intf) {
		kfree(buf);
		return -ENODEV;
	}
	urb = usb_alloc_urb(0, GFP_KERNEL);	/* 0 iso packets: bulk */
	if (!urb) {
		kfree(buf);
		return -ENOMEM;
	}
	usb_fill_bulk_urb(urb, lb->udev, usb_sndbulkpipe(lb->udev, lb->ep_out),
			  buf, len, lbusb_write_done, &done);
	/* The URB frees buf. The gadget ends a transfer on a short packet or
	 * when its LB_BUFSIZE buffer is full: a shorter write that is a
	 * multiple of wMaxPacketSize needs a terminating zero-length packet
	 * (URB_ZERO_PACKET adds one only in that case), a full-size one must
	 * not get one, or the gadget would see an extra empty transfer. */
	urb->transfer_flags |= URB_FREE_BUFFER;
	if (len < LB_BUFSIZE)
		urb->transfer_flags |= URB_ZERO_PACKET;

	ret = usb_submit_urb(urb, GFP_KERNEL);
	if (ret) {
		usb_free_urb(urb);	/* frees buf too (URB_FREE_BUFFER) */
		return ret;
	}
	if (!wait_for_completion_timeout(&done,
					 msecs_to_jiffies(LB_TIMEOUT_MS))) {
		usb_kill_urb(urb);	/* waits for the completion handler */
		ret = -ETIMEDOUT;
	} else {
		ret = urb->status ? urb->status : urb->actual_length;
	}
	usb_free_urb(urb);
	return ret;
}

static const struct file_operations lbusb_fops = {
	.owner	 = THIS_MODULE,
	.open	 = lbusb_open,
	.release = lbusb_release,
	.read	 = lbusb_read,
	.write	 = lbusb_write,
};

static struct usb_class_driver lbusb_class = {
	.name		= "lbusb%d",
	.fops		= &lbusb_fops,
	.minor_base	= LB_MINOR_BASE,
};

static int lbusb_probe(struct usb_interface *intf,
		       const struct usb_device_id *id)
{
	struct usb_host_interface *alt = intf->cur_altsetting;
	struct usb_endpoint_descriptor *in, *out;
	struct lbusb *lb;
	int err;

	/* Loopback has one interface with one bulk IN + one bulk OUT. */
	err = usb_find_common_endpoints(alt, &in, &out, NULL, NULL);
	if (err)
		return err;

	lb = kzalloc(sizeof(*lb), GFP_KERNEL);
	if (!lb)
		return -ENOMEM;
	lb->in_buf = kmalloc(LB_BUFSIZE, GFP_KERNEL);
	if (!lb->in_buf) {
		kfree(lb);
		return -ENOMEM;
	}
	kref_init(&lb->kref);
	mutex_init(&lb->io_mutex);
	lb->udev = usb_get_dev(interface_to_usbdev(intf));
	lb->intf = intf;
	lb->ep_in = in->bEndpointAddress;
	lb->ep_out = out->bEndpointAddress;
	lb->maxp_out = usb_endpoint_maxp(out);
	usb_set_intfdata(intf, lb);

	err = usb_register_dev(intf, &lbusb_class);
	if (err) {
		usb_set_intfdata(intf, NULL);
		kref_put(&lb->kref, lbusb_free);
		return err;
	}
	dev_info(&intf->dev,
		 "%04x:%04x \"%s\" %s, if#%u, IN 0x%02x OUT 0x%02x maxp %u -> minor %d\n",
		 le16_to_cpu(lb->udev->descriptor.idVendor),
		 le16_to_cpu(lb->udev->descriptor.idProduct),
		 lb->udev->product ?: "?", usb_speed_string(lb->udev->speed),
		 alt->desc.bInterfaceNumber, lb->ep_in, lb->ep_out,
		 lb->maxp_out, intf->minor);
	return 0;
}

static void lbusb_disconnect(struct usb_interface *intf)
{
	struct lbusb *lb = usb_get_intfdata(intf);
	int minor = intf->minor;

	usb_deregister_dev(intf, &lbusb_class);	/* no new open() */
	mutex_lock(&lb->io_mutex);
	lb->intf = NULL;			/* in-flight I/O sees -ENODEV */
	mutex_unlock(&lb->io_mutex);
	usb_set_intfdata(intf, NULL);
	kref_put(&lb->kref, lbusb_free);	/* open files keep their ref */
	dev_info(&intf->dev, "lbusb%d disconnected\n", minor - LB_MINOR_BASE);
}

static const struct usb_device_id lbusb_ids[] = {
	/* Match the vendor-specific interface only (class 0xff). */
	{ USB_DEVICE_AND_INTERFACE_INFO(LB_VID, LB_PID, USB_CLASS_VENDOR_SPEC,
					0, 0) },
	{ }
};
MODULE_DEVICE_TABLE(usb, lbusb_ids);

static struct usb_driver lbusb_driver = {
	.name		= "lbusb",
	.probe		= lbusb_probe,
	.disconnect	= lbusb_disconnect,
	.id_table	= lbusb_ids,
};
module_usb_driver(lbusb_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Host driver for the USB gadget Loopback function");
