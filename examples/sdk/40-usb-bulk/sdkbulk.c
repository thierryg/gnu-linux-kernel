// SPDX-License-Identifier: GPL-2.0
/*
 * sdkbulk - template of a generic USB interface driver with bulk endpoints.
 *
 * It binds to any interface that has one bulk IN and one bulk OUT endpoint
 * and whose VID:PID is in sdkbulk_ids[] (the lab uses the configfs "loopback"
 * gadget function on dummy_hcd at 1209:0001, a pid.codes test ID: every byte
 * written to the bulk OUT endpoint comes back on the bulk IN endpoint).
 * User space sees a character device /dev/sdkbulkN (usb_register_dev(), USB
 * major 180):
 *   write()  -> one bulk OUT URB per call, sent asynchronously; at most
 *               max_tx_urbs URBs in flight (a counting semaphore), all of them
 *               kept on an anchor so they can be killed in one call
 *   read()   -> one bulk IN URB into a coherent DMA buffer, read() sleeps
 *               until it completes (or rx_timeout_ms expires), then copies
 *   fsync()/close() -> wait for the in-flight OUT URBs and report their errors
 * sysfs: /sys/bus/usb/devices/B-P:C.I/sdkbulk_stats (counters), autosuspend
 * while the device node is closed, suspend/resume and pre/post_reset hooks.
 *
 * Object lifetime (the classic USB driver problem): the struct sdkbulk can be
 * reached from three places with independent lifetimes, the interface (probe
 * .. disconnect), open files (open .. release) and URBs in flight (submit ..
 * completion). A kref counts the first two; URBs are all killed before the
 * last reference can be dropped. After disconnect() the device is "dead" but
 * the memory stays until the last file is closed: every file operation checks
 * dev->disconnected under io_mutex and fails with -ENODEV.
 */
#include <linux/errno.h>
#include <linux/kref.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/semaphore.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/usb.h>

#define SDKBULK_MINOR_BASE	192	/* usb_register_dev() minors: 192.. */
#define SDKBULK_MAX_WRITE	(16 * 1024)	/* bytes per write() / OUT URB */

static unsigned int max_tx_urbs = 8;
module_param(max_tx_urbs, uint, 0444);
MODULE_PARM_DESC(max_tx_urbs, "maximum OUT URBs in flight per device (default 8)");

static unsigned int rx_buf_size = 4096;
module_param(rx_buf_size, uint, 0444);
MODULE_PARM_DESC(rx_buf_size, "size of the bulk IN buffer in bytes (default 4096)");

static unsigned int rx_timeout_ms = 2000;
module_param(rx_timeout_ms, uint, 0644);
MODULE_PARM_DESC(rx_timeout_ms, "read() timeout in ms, 0 = wait forever (default 2000)");

/*
 * The ID table: which devices this driver wants. USB_DEVICE() matches
 * VID:PID; USB_DEVICE_INTERFACE_CLASS() narrows it to the vendor-specific
 * interface (a composite device may have other interfaces for other drivers).
 * MODULE_DEVICE_TABLE() exports it as "usb:v1209p0001d*dc*...ic FF*" aliases
 * so that udev/modprobe autoload the module when the device appears.
 */
static const struct usb_device_id sdkbulk_ids[] = {
	{ USB_DEVICE_INTERFACE_CLASS(0x1209, 0x0001, USB_CLASS_VENDOR_SPEC) },
	{ }
};
MODULE_DEVICE_TABLE(usb, sdkbulk_ids);

struct sdkbulk {
	struct usb_device	*udev;		/* reference held (usb_get_dev) */
	struct usb_interface	*intf;		/* reference held (usb_get_intf) */
	struct kref		kref;		/* probe + one per open file */

	/*
	 * io_mutex protects "disconnected" and serializes URB submission
	 * against disconnect() and against pre_reset()/post_reset(): once
	 * disconnect() has set disconnected under io_mutex, nobody can submit
	 * a new URB, so killing the URBs after that is final.
	 */
	struct mutex		io_mutex;
	bool			disconnected;

	/* ---- OUT direction: asynchronous, up to max_tx_urbs in flight ---- */
	u8			ep_out;		/* endpoint address, e.g. 0x01 */
	struct usb_anchor	tx_anchor;	/* every OUT URB in flight */
	struct semaphore	tx_limit;	/* free OUT slots */
	spinlock_t		err_lock;	/* tx_error (URB completion: atomic) */
	int			tx_error;	/* first error of an OUT URB, reported
						 * by the next write()/fsync() */

	/* ---- IN direction: one URB, one coherent buffer, readers serialized */
	u8			ep_in;
	struct mutex		rx_mutex;	/* one reader at a time */
	struct urb		*rx_urb;
	u8			*rx_buf;	/* usb_alloc_coherent() */
	size_t			rx_size;
	size_t			rx_filled;	/* bytes received by the last URB */
	size_t			rx_copied;	/* bytes already given to user space */
	bool			rx_running;	/* URB submitted, not completed */
	int			rx_error;	/* status of the last IN URB */
	wait_queue_head_t	rx_wait;	/* woken by the IN completion */

	/* statistics, shown in sysfs */
	atomic64_t		tx_bytes, rx_bytes;
	atomic_t		tx_urbs, rx_urbs, errors;
};

static struct usb_driver sdkbulk_driver;

/* kref release: the last reference is gone (disconnected and all closed). */
static void sdkbulk_delete(struct kref *kref)
{
	struct sdkbulk *dev = container_of(kref, struct sdkbulk, kref);

	if (dev->rx_buf)
		usb_free_coherent(dev->udev, dev->rx_size, dev->rx_buf,
				  dev->rx_urb->transfer_dma);
	usb_free_urb(dev->rx_urb);
	usb_put_intf(dev->intf);
	usb_put_dev(dev->udev);
	kfree(dev);
}

/*
 * Bulk OUT completion. Called by the host controller driver when the URB is
 * finished, in atomic context (soft interrupt or HCD interrupt handler):
 * no sleeping, GFP_ATOMIC only. status is 0 or a negative errno:
 *   -ENOENT       usb_kill_urb()            -ECONNRESET  usb_unlink_urb()
 *   -ESHUTDOWN    device gone / HC stopped  -EPIPE       endpoint stalled
 *   -EPROTO, -EILSEQ, -ETIME, -EOVERFLOW    transmission errors
 * The first three are "normal" cancellations, not worth an error message.
 */
static void sdkbulk_tx_complete(struct urb *urb)
{
	struct sdkbulk *dev = urb->context;
	unsigned long flags;

	if (urb->status) {
		if (urb->status != -ENOENT && urb->status != -ECONNRESET &&
		    urb->status != -ESHUTDOWN)
			dev_err_ratelimited(&dev->intf->dev,
					    "bulk OUT failed: %d\n", urb->status);
		spin_lock_irqsave(&dev->err_lock, flags);
		if (!dev->tx_error)
			dev->tx_error = urb->status;
		spin_unlock_irqrestore(&dev->err_lock, flags);
		atomic_inc(&dev->errors);
	} else {
		atomic64_add(urb->actual_length, &dev->tx_bytes);
		atomic_inc(&dev->tx_urbs);
	}
	/* The buffer was kmalloc()ed by write(): kfree() is fine in IRQ. */
	kfree(urb->transfer_buffer);
	/* Give the slot back; the anchor drops its own URB reference. */
	up(&dev->tx_limit);
	usb_mark_last_busy(dev->udev);
}

/*
 * Bulk IN completion (atomic context). Records the result and wakes the
 * reader sleeping in sdkbulk_read(). The data stays in rx_buf.
 */
static void sdkbulk_rx_complete(struct urb *urb)
{
	struct sdkbulk *dev = urb->context;
	unsigned long flags;

	spin_lock_irqsave(&dev->err_lock, flags);
	dev->rx_error = urb->status;
	if (!urb->status) {
		dev->rx_filled = urb->actual_length;
		atomic64_add(urb->actual_length, &dev->rx_bytes);
		atomic_inc(&dev->rx_urbs);
	} else {
		dev->rx_filled = 0;
		if (urb->status != -ENOENT && urb->status != -ECONNRESET &&
		    urb->status != -ESHUTDOWN) {
			dev_err_ratelimited(&dev->intf->dev,
					    "bulk IN failed: %d\n", urb->status);
			atomic_inc(&dev->errors);
		}
	}
	dev->rx_copied = 0;
	dev->rx_running = false;
	spin_unlock_irqrestore(&dev->err_lock, flags);
	usb_mark_last_busy(dev->udev);
	wake_up_interruptible(&dev->rx_wait);
}

/*
 * Submit the IN URB. Caller holds rx_mutex. The URB always asks for the
 * whole buffer, whatever the read() size: a bulk IN transfer must be a
 * multiple of wMaxPacketSize, otherwise a full-size packet from the device
 * overflows the URB (-EOVERFLOW, "babble"). What read() does not take stays
 * in rx_buf for the next read().
 */
static int sdkbulk_rx_submit(struct sdkbulk *dev)
{
	int ret;

	mutex_lock(&dev->io_mutex);
	if (dev->disconnected) {
		mutex_unlock(&dev->io_mutex);
		return -ENODEV;
	}
	/* rx_size is a multiple of 512 (checked in probe) */
	usb_fill_bulk_urb(dev->rx_urb, dev->udev,
			  usb_rcvbulkpipe(dev->udev, dev->ep_in),
			  dev->rx_buf, dev->rx_size,
			  sdkbulk_rx_complete, dev);
	dev->rx_urb->transfer_flags |= URB_NO_TRANSFER_DMA_MAP;
	spin_lock_irq(&dev->err_lock);
	dev->rx_running = true;
	dev->rx_filled = 0;
	dev->rx_copied = 0;
	spin_unlock_irq(&dev->err_lock);
	/* GFP_KERNEL: process context, no spinlock held (a mutex is fine). */
	ret = usb_submit_urb(dev->rx_urb, GFP_KERNEL);
	if (ret) {
		dev_err(&dev->intf->dev, "submit bulk IN: %d\n", ret);
		spin_lock_irq(&dev->err_lock);
		dev->rx_running = false;
		spin_unlock_irq(&dev->err_lock);
		/* -ENODEV/-ESHUTDOWN: the device is going away */
		if (ret == -ESHUTDOWN)
			ret = -ENODEV;
		else if (ret != -ENOMEM && ret != -ENODEV)
			ret = -EIO;
	}
	mutex_unlock(&dev->io_mutex);
	return ret;
}

/*
 * open(): find our device from the minor number. usb_find_interface() and the
 * kref_get() run under the USB minor lock taken by usb_open(), so a racing
 * disconnect() cannot free dev in between (it calls usb_deregister_dev()
 * first, which takes the same lock).
 */
static int sdkbulk_open(struct inode *inode, struct file *file)
{
	struct usb_interface *intf;
	struct sdkbulk *dev;
	int ret;

	intf = usb_find_interface(&sdkbulk_driver, iminor(inode));
	if (!intf)
		return -ENODEV;
	dev = usb_get_intfdata(intf);
	if (!dev)
		return -ENODEV;

	/*
	 * Runtime PM: resume the device if it was autosuspended and keep it
	 * awake while the file is open (one usage count per open file).
	 */
	ret = usb_autopm_get_interface(intf);
	if (ret)
		return ret;
	kref_get(&dev->kref);
	file->private_data = dev;
	return 0;
}

/*
 * Wait for all OUT URBs (bounded by a timeout), then kill what is left.
 * Returns the pending OUT error, if any, and clears it.
 */
static int sdkbulk_drain_tx(struct sdkbulk *dev, unsigned int ms)
{
	int err;

	if (!usb_wait_anchor_empty_timeout(&dev->tx_anchor, ms))
		usb_kill_anchored_urbs(&dev->tx_anchor);
	spin_lock_irq(&dev->err_lock);
	err = dev->tx_error;
	dev->tx_error = 0;
	spin_unlock_irq(&dev->err_lock);
	return err;
}

/* release(): last close of this struct file. */
static int sdkbulk_release(struct inode *inode, struct file *file)
{
	struct sdkbulk *dev = file->private_data;

	mutex_lock(&dev->io_mutex);
	/* After disconnect() the core already dropped our PM usage counts. */
	if (!dev->disconnected)
		usb_autopm_put_interface(dev->intf);
	mutex_unlock(&dev->io_mutex);
	kref_put(&dev->kref, sdkbulk_delete);
	return 0;
}

/*
 * flush(): called on every close() of a file descriptor (also dup()s), the
 * place to report write errors to the program that made them.
 */
static int sdkbulk_flush(struct file *file, fl_owner_t id)
{
	struct sdkbulk *dev = file->private_data;
	int err;

	mutex_lock(&dev->io_mutex);
	err = sdkbulk_drain_tx(dev, 1000);
	mutex_unlock(&dev->io_mutex);
	/* -EPIPE: the device stalled; report other URB errors as -EIO. */
	return err ? (err == -EPIPE ? err : -EIO) : 0;
}

static int sdkbulk_fsync(struct file *file, loff_t start, loff_t end, int datasync)
{
	return sdkbulk_flush(file, NULL);
}

/*
 * read(): return buffered data first; otherwise submit one IN URB and sleep
 * until it completes. Only rx_mutex is held while sleeping, so write() from
 * another thread and disconnect() are not blocked by a waiting reader.
 */
static ssize_t sdkbulk_read(struct file *file, char __user *buf, size_t count,
			    loff_t *ppos)
{
	struct sdkbulk *dev = file->private_data;
	size_t avail, chunk;
	long left;
	ssize_t ret;
	int err;

	if (!count)
		return 0;
	ret = mutex_lock_interruptible(&dev->rx_mutex);
	if (ret)
		return ret;
	for (;;) {
		if (READ_ONCE(dev->disconnected)) {
			ret = -ENODEV;
			break;
		}
		if (READ_ONCE(dev->rx_running)) {
			/* An earlier read() timed out or was interrupted. */
			if (file->f_flags & O_NONBLOCK) {
				ret = -EAGAIN;
				break;
			}
			if (rx_timeout_ms) {
				left = wait_event_interruptible_timeout(dev->rx_wait,
						!READ_ONCE(dev->rx_running),
						msecs_to_jiffies(rx_timeout_ms));
				if (!left) {
					/*
					 * No data: cancel the URB so the next
					 * read() starts clean. usb_kill_urb()
					 * sleeps until the completion ran.
					 */
					usb_kill_urb(dev->rx_urb);
					ret = -ETIMEDOUT;
					break;
				}
				ret = left < 0 ? left : 0;
			} else {
				ret = wait_event_interruptible(dev->rx_wait,
						!READ_ONCE(dev->rx_running));
			}
			if (ret)	/* signal: the URB stays queued */
				break;
			continue;
		}
		/* No URB in flight: report its error, or its data. */
		spin_lock_irq(&dev->err_lock);
		err = dev->rx_error;
		dev->rx_error = 0;
		avail = dev->rx_filled - dev->rx_copied;
		spin_unlock_irq(&dev->err_lock);
		if (err && err != -ENOENT && err != -ECONNRESET) {
			/* -ESHUTDOWN: endpoints disabled, the device is leaving */
			ret = err == -EPIPE ? -EPIPE :
			      err == -ESHUTDOWN ? -ENODEV : -EIO;
			break;
		}
		if (avail) {
			chunk = min(avail, count);
			if (copy_to_user(buf, dev->rx_buf + dev->rx_copied, chunk)) {
				ret = -EFAULT;
				break;
			}
			dev->rx_copied += chunk;
			ret = chunk;
			break;
		}
		/* Nothing buffered (or a zero-length packet): start a transfer. */
		ret = sdkbulk_rx_submit(dev);
		if (ret)
			break;
		if (file->f_flags & O_NONBLOCK) {
			ret = -EAGAIN;	/* the data is for a later read() */
			break;
		}
	}
	mutex_unlock(&dev->rx_mutex);
	return ret;
}

/*
 * write(): copy the user data into a kmalloc() buffer (DMA-able: the USB core
 * maps it with dma_map_single() at submit time) and send it asynchronously.
 * Returns as soon as the URB is queued; errors show up on a later call.
 */
static ssize_t sdkbulk_write(struct file *file, const char __user *ubuf,
			     size_t count, loff_t *ppos)
{
	struct sdkbulk *dev = file->private_data;
	struct urb *urb;
	void *buf;
	int ret;

	if (!count)
		return 0;
	count = min_t(size_t, count, SDKBULK_MAX_WRITE);

	/* Flow control: wait for a free slot (or fail with -EAGAIN). */
	if (file->f_flags & O_NONBLOCK) {
		if (down_trylock(&dev->tx_limit))
			return -EAGAIN;
	} else if (down_interruptible(&dev->tx_limit)) {
		return -ERESTARTSYS;
	}

	/* Report an error of a previous URB once. */
	spin_lock_irq(&dev->err_lock);
	ret = dev->tx_error;
	dev->tx_error = 0;
	spin_unlock_irq(&dev->err_lock);
	if (ret) {
		ret = ret == -EPIPE ? ret : -EIO;
		goto err_up;
	}

	urb = usb_alloc_urb(0, GFP_KERNEL);	/* 0: no isochronous packets */
	if (!urb) {
		ret = -ENOMEM;
		goto err_up;
	}
	buf = memdup_user(ubuf, count);
	if (IS_ERR(buf)) {
		ret = PTR_ERR(buf);
		goto err_free_urb;
	}

	mutex_lock(&dev->io_mutex);
	if (dev->disconnected) {
		mutex_unlock(&dev->io_mutex);
		ret = -ENODEV;
		goto err_free_buf;
	}
	usb_fill_bulk_urb(urb, dev->udev, usb_sndbulkpipe(dev->udev, dev->ep_out),
			  buf, count, sdkbulk_tx_complete, dev);
	/*
	 * A write that is an exact multiple of wMaxPacketSize is terminated by
	 * a zero-length packet, so the device sees the end of the transfer.
	 */
	urb->transfer_flags |= URB_ZERO_PACKET;
	usb_anchor_urb(urb, &dev->tx_anchor);	/* the anchor takes a reference */
	ret = usb_submit_urb(urb, GFP_KERNEL);
	mutex_unlock(&dev->io_mutex);
	if (ret) {
		dev_err(&dev->intf->dev, "submit bulk OUT: %d\n", ret);
		usb_unanchor_urb(urb);
		goto err_free_buf;
	}
	/*
	 * Drop our reference: the URB lives until its completion handler has
	 * run (the HCD and the anchor hold references), then it is freed.
	 */
	usb_free_urb(urb);
	return count;

err_free_buf:
	kfree(buf);
err_free_urb:
	usb_free_urb(urb);
err_up:
	up(&dev->tx_limit);
	return ret;
}

static const struct file_operations sdkbulk_fops = {
	.owner		= THIS_MODULE,
	.open		= sdkbulk_open,
	.release	= sdkbulk_release,
	.read		= sdkbulk_read,
	.write		= sdkbulk_write,
	.flush		= sdkbulk_flush,
	.fsync		= sdkbulk_fsync,
	.llseek		= noop_llseek,
};

/*
 * usb_register_dev() allocates a minor of the USB major (180) from
 * minor_base and creates /dev/sdkbulkN through the "usbmisc" class.
 */
static struct usb_class_driver sdkbulk_class = {
	.name		= "sdkbulk%d",
	.fops		= &sdkbulk_fops,
	.minor_base	= SDKBULK_MINOR_BASE,
};

/* sysfs: /sys/bus/usb/devices/<intf>/sdkbulk_stats, created by the driver
 * core (usb_driver.dev_groups) after probe() and removed before disconnect(). */
static ssize_t sdkbulk_stats_show(struct device *d, struct device_attribute *attr,
				  char *buf)
{
	struct sdkbulk *dev = usb_get_intfdata(to_usb_interface(d));

	return sysfs_emit(buf,
			  "tx_bytes %lld tx_urbs %d rx_bytes %lld rx_urbs %d errors %d\n",
			  atomic64_read(&dev->tx_bytes), atomic_read(&dev->tx_urbs),
			  atomic64_read(&dev->rx_bytes), atomic_read(&dev->rx_urbs),
			  atomic_read(&dev->errors));
}
static DEVICE_ATTR_RO(sdkbulk_stats);

static struct attribute *sdkbulk_attrs[] = {
	&dev_attr_sdkbulk_stats.attr,
	NULL
};
ATTRIBUTE_GROUPS(sdkbulk);

/*
 * probe(): called by usbcore (process context, the device lock held) for each
 * interface that matches sdkbulk_ids[], with the interface in altsetting 0.
 * Return 0 to take the interface, -ENODEV if it is not ours after all.
 */
static int sdkbulk_probe(struct usb_interface *intf,
			 const struct usb_device_id *id)
{
	struct usb_endpoint_descriptor *in, *out;
	struct sdkbulk *dev;
	int ret;

	/* Never trust the descriptors: a broken or malicious device may lie. */
	ret = usb_find_common_endpoints(intf->cur_altsetting, &in, &out, NULL, NULL);
	if (ret) {
		dev_err(&intf->dev, "no bulk IN + bulk OUT endpoint pair\n");
		return ret;
	}
	if (!rx_buf_size || rx_buf_size % 512 || !max_tx_urbs) {
		dev_err(&intf->dev, "bad module parameters\n");
		return -EINVAL;
	}

	dev = kzalloc(sizeof(*dev), GFP_KERNEL);
	if (!dev)
		return -ENOMEM;
	kref_init(&dev->kref);
	mutex_init(&dev->io_mutex);
	mutex_init(&dev->rx_mutex);
	spin_lock_init(&dev->err_lock);
	init_waitqueue_head(&dev->rx_wait);
	init_usb_anchor(&dev->tx_anchor);
	sema_init(&dev->tx_limit, max_tx_urbs);
	dev->udev = usb_get_dev(interface_to_usbdev(intf));
	dev->intf = usb_get_intf(intf);
	dev->ep_in = in->bEndpointAddress;
	dev->ep_out = out->bEndpointAddress;
	dev->rx_size = rx_buf_size;

	/* From here, errors go through kref_put() -> sdkbulk_delete(). */
	dev->rx_urb = usb_alloc_urb(0, GFP_KERNEL);
	if (!dev->rx_urb) {
		ret = -ENOMEM;
		goto err_put;
	}
	/*
	 * Coherent buffer: allocated once, reused for every IN transfer, no
	 * map/unmap per URB (URB_NO_TRANSFER_DMA_MAP + transfer_dma).
	 */
	dev->rx_buf = usb_alloc_coherent(dev->udev, dev->rx_size, GFP_KERNEL,
					 &dev->rx_urb->transfer_dma);
	if (!dev->rx_buf) {
		ret = -ENOMEM;
		goto err_put;
	}

	usb_set_intfdata(intf, dev);
	/* Last: from now on user space can open the node. */
	ret = usb_register_dev(intf, &sdkbulk_class);
	if (ret) {
		dev_err(&intf->dev, "no minor available: %d\n", ret);
		usb_set_intfdata(intf, NULL);
		goto err_put;
	}
	dev_info(&intf->dev,
		 "sdkbulk%d: bulk IN 0x%02x OUT 0x%02x maxpacket %u, %s\n",
		 intf->minor - SDKBULK_MINOR_BASE, dev->ep_in, dev->ep_out,
		 usb_endpoint_maxp(in), usb_speed_string(dev->udev->speed));
	return 0;

err_put:
	kref_put(&dev->kref, sdkbulk_delete);
	return ret;
}

/*
 * disconnect(): the device was unplugged, the driver is unbound (rmmod,
 * sysfs unbind) or the configuration changes. Process context. usbcore has
 * already disabled the endpoints (URBs got -ESHUTDOWN/-ENOENT) unless
 * soft_unbind is set. Must stop all I/O; open files keep the memory alive.
 */
static void sdkbulk_disconnect(struct usb_interface *intf)
{
	struct sdkbulk *dev = usb_get_intfdata(intf);
	int minor = intf->minor;

	/* 1. No new open() can find us. */
	usb_deregister_dev(intf, &sdkbulk_class);

	/* 2. No new URB can be submitted. */
	mutex_lock(&dev->io_mutex);
	dev->disconnected = true;
	mutex_unlock(&dev->io_mutex);

	/* 3. Cancel what is in flight; wake readers (they see -ENODEV). */
	usb_kill_urb(dev->rx_urb);
	usb_kill_anchored_urbs(&dev->tx_anchor);
	wake_up_interruptible(&dev->rx_wait);

	/* 4. Drop the probe reference; open files hold theirs. */
	kref_put(&dev->kref, sdkbulk_delete);
	dev_info(&intf->dev, "sdkbulk%d disconnected\n", minor - SDKBULK_MINOR_BASE);
}

/* Stop all I/O: used by suspend() and pre_reset(). */
static void sdkbulk_stop_io(struct sdkbulk *dev)
{
	sdkbulk_drain_tx(dev, 1000);
	usb_kill_urb(dev->rx_urb);
}

/*
 * suspend(): system sleep (message.event PM_EVENT_SUSPEND/FREEZE...) or
 * runtime autosuspend (PMSG_IS_AUTO(message)). For autosuspend the usage
 * count is 0, i.e. no file is open, so nothing is in flight; for system
 * suspend files may be open: stop the I/O. Returning an error (for
 * autosuspend: -EBUSY) vetoes the suspend.
 */
static int sdkbulk_suspend(struct usb_interface *intf, pm_message_t message)
{
	struct sdkbulk *dev = usb_get_intfdata(intf);

	if (!dev)
		return 0;
	sdkbulk_stop_io(dev);
	dev_dbg(&intf->dev, "%s suspend\n", PMSG_IS_AUTO(message) ? "auto" : "system");
	return 0;
}

/*
 * resume(): the device kept its state. Nothing to restart here: the IN URB
 * is submitted on demand by read(). A driver with a permanently running
 * interrupt URB would resubmit it here.
 */
static int sdkbulk_resume(struct usb_interface *intf)
{
	dev_dbg(&intf->dev, "resume\n");
	return 0;
}

/*
 * reset_resume(): the device lost power during suspend and was reset: its
 * state (configuration of a real device: registers, modes) must be restored.
 * Report an error to the next reader since data may have been lost.
 */
static int sdkbulk_reset_resume(struct usb_interface *intf)
{
	struct sdkbulk *dev = usb_get_intfdata(intf);

	spin_lock_irq(&dev->err_lock);
	dev->rx_error = -EPIPE;
	spin_unlock_irq(&dev->err_lock);
	return 0;
}

/*
 * pre_reset()/post_reset(): someone (another driver, usbdevfs
 * USBDEVFS_RESET, error recovery) resets the device with
 * usb_reset_device(). Quiesce I/O and hold io_mutex across the reset so no
 * URB is submitted to a device in the middle of a reset.
 */
static int sdkbulk_pre_reset(struct usb_interface *intf)
{
	struct sdkbulk *dev = usb_get_intfdata(intf);

	mutex_lock(&dev->io_mutex);
	sdkbulk_stop_io(dev);
	return 0;
}

static int sdkbulk_post_reset(struct usb_interface *intf)
{
	struct sdkbulk *dev = usb_get_intfdata(intf);

	spin_lock_irq(&dev->err_lock);
	dev->rx_error = -EPIPE;	/* data toggles reset: tell the reader */
	spin_unlock_irq(&dev->err_lock);
	mutex_unlock(&dev->io_mutex);
	return 0;
}

static struct usb_driver sdkbulk_driver = {
	.name			= "sdkbulk",
	.probe			= sdkbulk_probe,
	.disconnect		= sdkbulk_disconnect,
	.suspend		= sdkbulk_suspend,
	.resume			= sdkbulk_resume,
	.reset_resume		= sdkbulk_reset_resume,
	.pre_reset		= sdkbulk_pre_reset,
	.post_reset		= sdkbulk_post_reset,
	.id_table		= sdkbulk_ids,
	.dev_groups		= sdkbulk_groups,
	/* the device may be autosuspended when no file is open */
	.supports_autosuspend	= 1,
};

/* module_usb_driver(): module_init/exit calling usb_register/usb_deregister */
module_usb_driver(sdkbulk_driver);

MODULE_DESCRIPTION("SDK template: generic USB bulk driver (URBs, anchors, autosuspend)");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
