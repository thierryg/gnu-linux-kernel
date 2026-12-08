// SPDX-License-Identifier: GPL-2.0
/*
 * sdkgadget - template of a USB gadget FUNCTION driver (device side).
 *
 * Linux runs on the device (a board with a USB device controller, UDC); the
 * gadget stack makes it look like a USB peripheral to a host:
 *   UDC driver (dwc2, dwc3, chipidea, musb... dummy_hcd in the lab)
 *     <- composite framework (libcomposite: enumeration, ep0, descriptors,
 *        configurations, strings)
 *        <- functions (usb_function): acm, ecm, mass_storage, hid, ffs ...
 *           and this one, assembled into a device by configfs.
 *
 * This function has one vendor-specific interface:
 *   bulk OUT -> "processing" (mode 0: echo, mode 1: upper case) -> bulk IN
 *   interrupt IN: an 8-byte status (sequence number, byte count) after each
 *                 processed buffer
 *   ep0 vendor requests: SDKG_REQ_GET_STATS (IN, 16 bytes), SDKG_REQ_SET_MODE
 *                 (OUT, mode in wValue)
 *   configfs attributes of the instance: buflen, qlen
 * Its life cycle, driven by the composite core:
 *   alloc_inst  mkdir functions/sdkgadget.NAME (configfs)
 *   alloc_func  ln -s into a configuration
 *   bind        echo UDC > .../UDC: get interface/string IDs, endpoints
 *   set_alt     the host selected the configuration/altsetting: enable the
 *               endpoints, allocate and queue the requests
 *   disable     reset, disconnect, configuration change: disable endpoints
 *               (every queued request completes with -ESHUTDOWN)
 *   setup       class/vendor control requests to our interface
 *   suspend/resume  USB bus suspend/resume
 *   unbind, free_func, free_inst   the reverse, on teardown
 * Every request completion runs in interrupt context (UDC IRQ handler).
 */
#include <linux/ctype.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/usb/composite.h>
#include <linux/usb/gadget.h>

#define SDKG_REQ_GET_STATS	0x01
#define SDKG_REQ_SET_MODE	0x02
#define SDKG_STATUS_LEN		8

/* --------------------------------------------------------- descriptors -- */

static struct usb_interface_descriptor sdkg_intf = {
	.bLength		= USB_DT_INTERFACE_SIZE,
	.bDescriptorType	= USB_DT_INTERFACE,
	.bNumEndpoints		= 3,
	.bInterfaceClass	= USB_CLASS_VENDOR_SPEC,
	/* bInterfaceNumber, iInterface: assigned in bind() */
};

/* full speed: bulk max 64 bytes; addresses filled by usb_ep_autoconfig() */
static struct usb_endpoint_descriptor fs_out_desc = {
	.bLength		= USB_DT_ENDPOINT_SIZE,
	.bDescriptorType	= USB_DT_ENDPOINT,
	.bEndpointAddress	= USB_DIR_OUT,
	.bmAttributes		= USB_ENDPOINT_XFER_BULK,
};

static struct usb_endpoint_descriptor fs_in_desc = {
	.bLength		= USB_DT_ENDPOINT_SIZE,
	.bDescriptorType	= USB_DT_ENDPOINT,
	.bEndpointAddress	= USB_DIR_IN,
	.bmAttributes		= USB_ENDPOINT_XFER_BULK,
};

static struct usb_endpoint_descriptor fs_status_desc = {
	.bLength		= USB_DT_ENDPOINT_SIZE,
	.bDescriptorType	= USB_DT_ENDPOINT,
	.bEndpointAddress	= USB_DIR_IN,
	.bmAttributes		= USB_ENDPOINT_XFER_INT,
	.wMaxPacketSize		= cpu_to_le16(SDKG_STATUS_LEN),
	.bInterval		= 1,		/* 1 ms (full speed: frames) */
};

static struct usb_descriptor_header *fs_descs[] = {
	(struct usb_descriptor_header *)&sdkg_intf,
	(struct usb_descriptor_header *)&fs_out_desc,
	(struct usb_descriptor_header *)&fs_in_desc,
	(struct usb_descriptor_header *)&fs_status_desc,
	NULL,
};

/* high speed: bulk max 512 bytes, interval in 125 us microframes, 2^(n-1) */
static struct usb_endpoint_descriptor hs_out_desc = {
	.bLength		= USB_DT_ENDPOINT_SIZE,
	.bDescriptorType	= USB_DT_ENDPOINT,
	.bmAttributes		= USB_ENDPOINT_XFER_BULK,
	.wMaxPacketSize		= cpu_to_le16(512),
};

static struct usb_endpoint_descriptor hs_in_desc = {
	.bLength		= USB_DT_ENDPOINT_SIZE,
	.bDescriptorType	= USB_DT_ENDPOINT,
	.bmAttributes		= USB_ENDPOINT_XFER_BULK,
	.wMaxPacketSize		= cpu_to_le16(512),
};

static struct usb_endpoint_descriptor hs_status_desc = {
	.bLength		= USB_DT_ENDPOINT_SIZE,
	.bDescriptorType	= USB_DT_ENDPOINT,
	.bmAttributes		= USB_ENDPOINT_XFER_INT,
	.wMaxPacketSize		= cpu_to_le16(SDKG_STATUS_LEN),
	.bInterval		= 4,		/* 2^(4-1) x 125 us = 1 ms */
};

static struct usb_descriptor_header *hs_descs[] = {
	(struct usb_descriptor_header *)&sdkg_intf,
	(struct usb_descriptor_header *)&hs_out_desc,
	(struct usb_descriptor_header *)&hs_in_desc,
	(struct usb_descriptor_header *)&hs_status_desc,
	NULL,
};

/* SuperSpeed: 1024-byte bulk packets, each endpoint has a companion */
static struct usb_endpoint_descriptor ss_out_desc = {
	.bLength		= USB_DT_ENDPOINT_SIZE,
	.bDescriptorType	= USB_DT_ENDPOINT,
	.bmAttributes		= USB_ENDPOINT_XFER_BULK,
	.wMaxPacketSize		= cpu_to_le16(1024),
};

static struct usb_endpoint_descriptor ss_in_desc = {
	.bLength		= USB_DT_ENDPOINT_SIZE,
	.bDescriptorType	= USB_DT_ENDPOINT,
	.bmAttributes		= USB_ENDPOINT_XFER_BULK,
	.wMaxPacketSize		= cpu_to_le16(1024),
};

static struct usb_ss_ep_comp_descriptor ss_bulk_comp_desc = {
	.bLength		= USB_DT_SS_EP_COMP_SIZE,
	.bDescriptorType	= USB_DT_SS_ENDPOINT_COMP,
};

static struct usb_endpoint_descriptor ss_status_desc = {
	.bLength		= USB_DT_ENDPOINT_SIZE,
	.bDescriptorType	= USB_DT_ENDPOINT,
	.bmAttributes		= USB_ENDPOINT_XFER_INT,
	.wMaxPacketSize		= cpu_to_le16(SDKG_STATUS_LEN),
	.bInterval		= 4,
};

static struct usb_ss_ep_comp_descriptor ss_status_comp_desc = {
	.bLength		= USB_DT_SS_EP_COMP_SIZE,
	.bDescriptorType	= USB_DT_SS_ENDPOINT_COMP,
	.wBytesPerInterval	= cpu_to_le16(SDKG_STATUS_LEN),
};

static struct usb_descriptor_header *ss_descs[] = {
	(struct usb_descriptor_header *)&sdkg_intf,
	(struct usb_descriptor_header *)&ss_out_desc,
	(struct usb_descriptor_header *)&ss_bulk_comp_desc,
	(struct usb_descriptor_header *)&ss_in_desc,
	(struct usb_descriptor_header *)&ss_bulk_comp_desc,
	(struct usb_descriptor_header *)&ss_status_desc,
	(struct usb_descriptor_header *)&ss_status_comp_desc,
	NULL,
};

static struct usb_string sdkg_string_defs[] = {
	[0].s = "SDK gadget function",
	{ }
};

static struct usb_gadget_strings sdkg_string_table = {
	.language	= 0x0409,	/* en-US */
	.strings	= sdkg_string_defs,
};

static struct usb_gadget_strings *sdkg_strings[] = {
	&sdkg_string_table,
	NULL,
};

/* ------------------------------------------------------- data structures */

/* function instance = the configfs directory functions/sdkgadget.NAME */
struct sdkg_opts {
	struct usb_function_instance	func_inst;
	struct mutex			lock;	/* buflen, qlen, refcnt */
	unsigned int			buflen;
	unsigned int			qlen;
	int				refcnt;	/* functions using these opts */
};

/* function = the instance linked into one configuration */
struct sdkg {
	struct usb_function	function;
	struct usb_ep		*out_ep, *in_ep, *status_ep;
	unsigned int		buflen, qlen;

	spinlock_t		lock;		/* everything below (IRQ context) */
	struct usb_request	*status_req;	/* NULL when not allocated */
	bool			status_busy;	/* status_req queued */
	u32			seq;
	u32			mode;
	u64			rx_bytes, tx_bytes;
	u32			transfers;
	unsigned int		suspended;
};

static inline struct sdkg *func_to_sdkg(struct usb_function *f)
{
	return container_of(f, struct sdkg, function);
}

/* -------------------------------------------------------------- requests */

static struct usb_request *sdkg_alloc_req(struct usb_ep *ep, unsigned int len)
{
	struct usb_request *req = usb_ep_alloc_request(ep, GFP_ATOMIC);

	if (!req)
		return NULL;
	req->length = len;
	req->buf = kmalloc(len, GFP_ATOMIC);	/* DMA-able: the UDC maps it */
	if (!req->buf) {
		usb_ep_free_request(ep, req);
		return NULL;
	}
	return req;
}

static void sdkg_free_req(struct usb_ep *ep, struct usb_request *req)
{
	kfree(req->buf);
	usb_ep_free_request(ep, req);
}

/*
 * Prepare a status notification if the interrupt endpoint is idle (called
 * with g->lock held); the caller queues the returned request AFTER dropping
 * the lock: a UDC may call the completion from inside usb_ep_queue() (the
 * dummy_hcd UDC does for short IN transfers), and the completion takes
 * g->lock.
 */
static struct usb_request *sdkg_prepare_status(struct sdkg *g, u32 bytes)
{
	struct usb_request *req = g->status_req;
	__le32 *st;

	if (!req || g->status_busy)
		return NULL;		/* previous status not read yet: coalesce */
	st = req->buf;
	st[0] = cpu_to_le32(++g->seq);
	st[1] = cpu_to_le32(bytes);
	req->length = SDKG_STATUS_LEN;
	g->status_busy = true;
	return req;
}

static void sdkg_queue_status(struct sdkg *g, struct usb_request *req)
{
	unsigned long flags;

	if (!req || !usb_ep_queue(g->status_ep, req, GFP_ATOMIC))
		return;
	spin_lock_irqsave(&g->lock, flags);
	g->status_busy = false;
	spin_unlock_irqrestore(&g->lock, flags);
}

static void sdkg_status_complete(struct usb_ep *ep, struct usb_request *req)
{
	struct sdkg *g = ep->driver_data;
	unsigned long flags;

	spin_lock_irqsave(&g->lock, flags);
	g->status_busy = false;
	if (req->status == -ESHUTDOWN || req->status == -ECONNRESET ||
	    req->status == -ECONNABORTED) {
		/* endpoint disabled: the request dies here */
		g->status_req = NULL;
		spin_unlock_irqrestore(&g->lock, flags);
		sdkg_free_req(ep, req);
		return;
	}
	spin_unlock_irqrestore(&g->lock, flags);
}

/*
 * Bulk completion, for both directions. Each OUT request is paired with an
 * IN request sharing its buffer (req->context points to the partner):
 * OUT done -> process in place -> queue the IN partner; IN done -> requeue
 * the OUT partner. qlen pairs, so up to qlen buffers in flight.
 */
static void sdkg_bulk_complete(struct usb_ep *ep, struct usb_request *req)
{
	struct sdkg *g = ep->driver_data;
	struct usb_request *partner = req->context;
	struct usb_request *status = NULL;
	struct usb_ep *next_ep;
	unsigned long flags;
	int ret;

	switch (req->status) {
	case 0:
		break;
	case -ECONNABORTED:	/* hardware forced endpoint reset */
	case -ECONNRESET:	/* request dequeued */
	case -ESHUTDOWN:	/* disconnect / endpoint disabled */
	default:
		if (req->status != -ESHUTDOWN && req->status != -ECONNRESET &&
		    req->status != -ECONNABORTED)
			ERROR(g->function.config->cdev, "%s: status %d\n", ep->name,
			      req->status);
		/* free the pair: exactly one of the two was queued */
		if (ep == g->out_ep) {
			usb_ep_free_request(g->in_ep, partner);	/* shared buf */
			sdkg_free_req(ep, req);
		} else {
			usb_ep_free_request(ep, req);
			sdkg_free_req(g->out_ep, partner);
		}
		return;
	}

	spin_lock_irqsave(&g->lock, flags);
	if (ep == g->out_ep) {
		u8 *p = req->buf;
		unsigned int i;

		if (g->mode == 1)
			for (i = 0; i < req->actual; i++)
				p[i] = toupper(p[i]);
		g->rx_bytes += req->actual;
		g->transfers++;
		partner->length = req->actual;
		/* a short transfer ends with a short packet; if the length is a
		 * multiple of maxpacket, send a ZLP so the host read ends */
		partner->zero = 1;
		status = sdkg_prepare_status(g, req->actual);
		next_ep = g->in_ep;
	} else {
		g->tx_bytes += req->actual;
		partner->length = g->buflen;
		next_ep = g->out_ep;
	}
	spin_unlock_irqrestore(&g->lock, flags);

	/* never call usb_ep_queue() with g->lock held (see above) */
	sdkg_queue_status(g, status);
	ret = usb_ep_queue(next_ep, partner, GFP_ATOMIC);
	if (ret) {
		ERROR(g->function.config->cdev, "requeue on %s: %d\n", next_ep->name,
		      ret);
		/* partner not queued: req (just completed) and partner die */
		if (ep == g->out_ep) {
			usb_ep_free_request(g->in_ep, partner);
			sdkg_free_req(ep, req);
		} else {
			usb_ep_free_request(ep, req);
			sdkg_free_req(g->out_ep, partner);
		}
	}
}

/* ------------------------------------------------------ enable/disable -- */

static void sdkg_disable_eps(struct sdkg *g)
{
	unsigned long flags;
	struct usb_request *req = NULL;

	/* usb_ep_disable() completes the queued requests (-ESHUTDOWN) */
	usb_ep_disable(g->out_ep);
	usb_ep_disable(g->in_ep);
	usb_ep_disable(g->status_ep);
	spin_lock_irqsave(&g->lock, flags);
	if (g->status_req && !g->status_busy) {
		req = g->status_req;	/* idle: nobody else will free it */
		g->status_req = NULL;
	}
	spin_unlock_irqrestore(&g->lock, flags);
	if (req)
		sdkg_free_req(g->status_ep, req);
}

static int sdkg_enable_ep(struct usb_composite_dev *cdev, struct sdkg *g,
			  struct usb_ep *ep)
{
	int ret;

	/* pick the FS/HS/SS descriptor matching the connection speed */
	ret = config_ep_by_speed(cdev->gadget, &g->function, ep);
	if (ret)
		return ret;
	ret = usb_ep_enable(ep);
	if (ret)
		return ret;
	ep->driver_data = g;
	return 0;
}

static int sdkg_enable(struct usb_composite_dev *cdev, struct sdkg *g)
{
	struct usb_request *out, *in;
	unsigned int i;
	int ret;

	ret = sdkg_enable_ep(cdev, g, g->out_ep);
	if (ret)
		return ret;
	ret = sdkg_enable_ep(cdev, g, g->in_ep);
	if (ret)
		goto err_out;
	ret = sdkg_enable_ep(cdev, g, g->status_ep);
	if (ret)
		goto err_in;

	g->status_req = sdkg_alloc_req(g->status_ep, SDKG_STATUS_LEN);
	if (!g->status_req) {
		ret = -ENOMEM;
		goto err_status;
	}
	g->status_req->complete = sdkg_status_complete;
	g->status_busy = false;

	for (i = 0; i < g->qlen; i++) {
		out = sdkg_alloc_req(g->out_ep, g->buflen);
		in = usb_ep_alloc_request(g->in_ep, GFP_ATOMIC);
		if (!out || !in) {
			if (out)
				sdkg_free_req(g->out_ep, out);
			if (in)
				usb_ep_free_request(g->in_ep, in);
			ret = -ENOMEM;
			goto err_status;
		}
		in->buf = out->buf;		/* shared buffer */
		out->context = in;
		in->context = out;
		out->complete = sdkg_bulk_complete;
		in->complete = sdkg_bulk_complete;
		ret = usb_ep_queue(g->out_ep, out, GFP_ATOMIC);
		if (ret) {
			usb_ep_free_request(g->in_ep, in);
			sdkg_free_req(g->out_ep, out);
			goto err_status;
		}
	}
	return 0;

err_status:
	/* disabling completes (and frees) what was queued */
	sdkg_disable_eps(g);
	return ret;
err_in:
	usb_ep_disable(g->in_ep);
err_out:
	usb_ep_disable(g->out_ep);
	return ret;
}

/* ------------------------------------------------------------ callbacks -- */

/*
 * bind(): the gadget is being bound to a UDC (echo UDC > configfs). Process
 * context. Allocate interface and string IDs and the endpoints.
 */
static int sdkg_bind(struct usb_configuration *c, struct usb_function *f)
{
	struct usb_composite_dev *cdev = c->cdev;
	struct sdkg *g = func_to_sdkg(f);
	struct usb_string *us;
	int id, ret;

	id = usb_interface_id(c, f);
	if (id < 0)
		return id;
	sdkg_intf.bInterfaceNumber = id;

	us = usb_gstrings_attach(cdev, sdkg_strings, ARRAY_SIZE(sdkg_string_defs) - 1);
	if (IS_ERR(us))
		return PTR_ERR(us);
	sdkg_intf.iInterface = us[0].id;

	/* usb_ep_autoconfig() picks a free UDC endpoint matching the
	 * descriptor and writes its address into it */
	g->out_ep = usb_ep_autoconfig(cdev->gadget, &fs_out_desc);
	g->in_ep = usb_ep_autoconfig(cdev->gadget, &fs_in_desc);
	g->status_ep = usb_ep_autoconfig(cdev->gadget, &fs_status_desc);
	if (!g->out_ep || !g->in_ep || !g->status_ep) {
		ERROR(cdev, "%s: cannot autoconfigure on %s\n", f->name,
		      cdev->gadget->name);
		return -ENODEV;
	}
	hs_out_desc.bEndpointAddress = fs_out_desc.bEndpointAddress;
	hs_in_desc.bEndpointAddress = fs_in_desc.bEndpointAddress;
	hs_status_desc.bEndpointAddress = fs_status_desc.bEndpointAddress;
	ss_out_desc.bEndpointAddress = fs_out_desc.bEndpointAddress;
	ss_in_desc.bEndpointAddress = fs_in_desc.bEndpointAddress;
	ss_status_desc.bEndpointAddress = fs_status_desc.bEndpointAddress;

	/* copies the descriptor sets into f->fs_descriptors, ... */
	ret = usb_assign_descriptors(f, fs_descs, hs_descs, ss_descs, ss_descs);
	if (ret)
		return ret;
	INFO(cdev, "%s: interface %d, OUT %s, IN %s, status %s\n", f->name, id,
	     g->out_ep->name, g->in_ep->name, g->status_ep->name);
	return 0;
}

/*
 * set_alt(): SET_CONFIGURATION or SET_INTERFACE from the host (atomic
 * context: ep0 interrupt). (Re)start the data path.
 */
static int sdkg_set_alt(struct usb_function *f, unsigned int intf, unsigned int alt)
{
	struct sdkg *g = func_to_sdkg(f);

	if (alt)
		return -EINVAL;
	sdkg_disable_eps(g);
	return sdkg_enable(f->config->cdev, g);
}

/* disable(): reset/disconnect/new configuration (atomic context). */
static void sdkg_disable(struct usb_function *f)
{
	sdkg_disable_eps(func_to_sdkg(f));
}

/*
 * setup(): a class or vendor control request addressed to our interface
 * (wIndex = interface number). Atomic context. Queue the data/status stage
 * on ep0 with cdev->req and return its length, or < 0 to STALL.
 */
static int sdkg_setup(struct usb_function *f, const struct usb_ctrlrequest *ctrl)
{
	struct usb_composite_dev *cdev = f->config->cdev;
	struct usb_request *req = cdev->req;
	struct sdkg *g = func_to_sdkg(f);
	u16 w_value = le16_to_cpu(ctrl->wValue);
	u16 w_length = le16_to_cpu(ctrl->wLength);
	unsigned long flags;
	__le32 *st = req->buf;
	int value = -EOPNOTSUPP;

	if ((ctrl->bRequestType & USB_TYPE_MASK) != USB_TYPE_VENDOR)
		return -EOPNOTSUPP;
	switch (ctrl->bRequest) {
	case SDKG_REQ_GET_STATS:
		if (!(ctrl->bRequestType & USB_DIR_IN) || w_length < 16)
			break;
		spin_lock_irqsave(&g->lock, flags);
		st[0] = cpu_to_le32(lower_32_bits(g->rx_bytes));
		st[1] = cpu_to_le32(lower_32_bits(g->tx_bytes));
		st[2] = cpu_to_le32(g->transfers);
		st[3] = cpu_to_le32(g->mode);
		spin_unlock_irqrestore(&g->lock, flags);
		value = 16;
		break;
	case SDKG_REQ_SET_MODE:
		if (ctrl->bRequestType & USB_DIR_IN || w_length || w_value > 1)
			break;
		spin_lock_irqsave(&g->lock, flags);
		g->mode = w_value;
		spin_unlock_irqrestore(&g->lock, flags);
		value = 0;	/* no data stage: status stage only */
		break;
	}
	if (value < 0) {
		DBG(cdev, "stall req %02x.%02x\n", ctrl->bRequestType, ctrl->bRequest);
		return value;
	}
	req->zero = 0;
	req->length = value;
	value = usb_ep_queue(cdev->gadget->ep0, req, GFP_ATOMIC);
	if (value < 0)
		ERROR(cdev, "ep0 response: %d\n", value);
	return value;
}

/* suspend()/resume(): USB bus suspend (host suspended the port). */
static void sdkg_suspend(struct usb_function *f)
{
	struct sdkg *g = func_to_sdkg(f);

	g->suspended++;
	DBG(f->config->cdev, "suspend #%u\n", g->suspended);
}

static void sdkg_resume(struct usb_function *f)
{
	DBG(f->config->cdev, "resume\n");
}

/* free_func(): the function is unlinked from the configuration. */
static void sdkg_free_func(struct usb_function *f)
{
	struct sdkg_opts *opts = container_of(f->fi, struct sdkg_opts, func_inst);

	mutex_lock(&opts->lock);
	opts->refcnt--;
	mutex_unlock(&opts->lock);
	usb_free_all_descriptors(f);
	kfree(func_to_sdkg(f));
}

/* alloc_func(): ln -s functions/sdkgadget.X configs/c.1/ */
static struct usb_function *sdkg_alloc_func(struct usb_function_instance *fi)
{
	struct sdkg_opts *opts = container_of(fi, struct sdkg_opts, func_inst);
	struct sdkg *g;

	g = kzalloc(sizeof(*g), GFP_KERNEL);
	if (!g)
		return ERR_PTR(-ENOMEM);
	spin_lock_init(&g->lock);
	mutex_lock(&opts->lock);
	opts->refcnt++;		/* attributes are now read-only */
	g->buflen = opts->buflen;
	g->qlen = opts->qlen;
	mutex_unlock(&opts->lock);

	g->function.name = "sdkgadget";
	g->function.strings = sdkg_strings;
	g->function.bind = sdkg_bind;
	g->function.set_alt = sdkg_set_alt;
	g->function.disable = sdkg_disable;
	g->function.setup = sdkg_setup;
	g->function.suspend = sdkg_suspend;
	g->function.resume = sdkg_resume;
	g->function.free_func = sdkg_free_func;
	return &g->function;
}

/* ------------------------------------------------------------- configfs -- */

static inline struct sdkg_opts *to_sdkg_opts(struct config_item *item)
{
	return container_of(to_config_group(item), struct sdkg_opts, func_inst.group);
}

static void sdkg_attr_release(struct config_item *item)
{
	usb_put_function_instance(&to_sdkg_opts(item)->func_inst);
}

static const struct configfs_item_operations sdkg_item_ops = {
	.release	= sdkg_attr_release,
};

/* one show/store pair per attribute; writes refused once in use */
#define SDKG_ATTR(_name, _min, _max)						\
static ssize_t sdkg_opts_##_name##_show(struct config_item *item, char *page)	\
{										\
	struct sdkg_opts *opts = to_sdkg_opts(item);				\
	int ret;								\
										\
	mutex_lock(&opts->lock);						\
	ret = sysfs_emit(page, "%u\n", opts->_name);				\
	mutex_unlock(&opts->lock);						\
	return ret;								\
}										\
static ssize_t sdkg_opts_##_name##_store(struct config_item *item,		\
					 const char *page, size_t len)		\
{										\
	struct sdkg_opts *opts = to_sdkg_opts(item);				\
	unsigned int v;								\
	int ret;								\
										\
	ret = kstrtouint(page, 0, &v);						\
	if (ret)								\
		return ret;							\
	if (v < (_min) || v > (_max))						\
		return -EINVAL;							\
	mutex_lock(&opts->lock);						\
	if (opts->refcnt) {							\
		ret = -EBUSY;							\
	} else {								\
		opts->_name = v;						\
		ret = len;							\
	}									\
	mutex_unlock(&opts->lock);						\
	return ret;								\
}										\
CONFIGFS_ATTR(sdkg_opts_, _name)

SDKG_ATTR(buflen, 64, 65536);
SDKG_ATTR(qlen, 1, 64);

static struct configfs_attribute *sdkg_attrs[] = {
	&sdkg_opts_attr_buflen,
	&sdkg_opts_attr_qlen,
	NULL,
};

static const struct config_item_type sdkg_func_type = {
	.ct_item_ops	= &sdkg_item_ops,
	.ct_attrs	= sdkg_attrs,
	.ct_owner	= THIS_MODULE,
};

static void sdkg_free_inst(struct usb_function_instance *fi)
{
	kfree(container_of(fi, struct sdkg_opts, func_inst));
}

/* alloc_inst(): mkdir functions/sdkgadget.NAME */
static struct usb_function_instance *sdkg_alloc_inst(void)
{
	struct sdkg_opts *opts;

	opts = kzalloc(sizeof(*opts), GFP_KERNEL);
	if (!opts)
		return ERR_PTR(-ENOMEM);
	mutex_init(&opts->lock);
	opts->buflen = 4096;
	opts->qlen = 8;
	opts->func_inst.free_func_inst = sdkg_free_inst;
	config_group_init_type_name(&opts->func_inst.group, "", &sdkg_func_type);
	return &opts->func_inst;
}

/*
 * Registers the function driver "sdkgadget" with the composite core and adds
 * MODULE_ALIAS("usbfunc:sdkgadget"): configfs request_module()s it on mkdir.
 */
DECLARE_USB_FUNCTION_INIT(sdkgadget, sdkg_alloc_inst, sdkg_alloc_func);

MODULE_DESCRIPTION("SDK template: USB gadget function (bulk, interrupt, ep0 requests)");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
