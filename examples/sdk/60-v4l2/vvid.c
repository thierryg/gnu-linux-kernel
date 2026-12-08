// SPDX-License-Identifier: GPL-2.0
/*
 * vvid.c - SDK template: a minimal V4L2 video capture driver.
 *
 * The "sensor" is a kernel thread producing frames at 30 fps: color bars
 * (YUYV 4:2:2 or 8-bit GREY), scrolling by one bar width every 8 frames,
 * whose luma follows the BRIGHTNESS control and whose order follows HFLIP.
 * Frames go into videobuf2 buffers allocated with vb2_vmalloc_memops.
 *
 * Objects (and who frees them):
 *   struct vvid            kzalloc'ed, freed by v4l2_device.release when
 *                          the last reference drops (an open file may
 *                          outlive the unbind of the device: no devm here)
 *   struct v4l2_device     top-level object, owns controls and refcount
 *   struct video_device    /dev/videoN, embedded, release_empty
 *   struct vb2_queue       buffer queue, ioctls and fops through vb2 helpers
 *   struct v4l2_ctrl_handler  BRIGHTNESS and HFLIP controls
 *
 * Real hardware: allocate with vb2_dma_contig_memops (or dma_sg), program
 * the DMA address of each queued buffer (vb2_dma_contig_plane_dma_addr)
 * into the capture engine in buf_queue/start_streaming, and complete the
 * buffer from the end-of-frame interrupt. Sensors are separate v4l2_subdev
 * drivers (I2C) linked through the media controller and fwnode endpoints.
 */
#include <linux/delay.h>
#include <linux/freezer.h>
#include <linux/kthread.h>
#include <linux/list.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-event.h>
#include <media/v4l2-ioctl.h>
#include <media/videobuf2-v4l2.h>
#include <media/videobuf2-vmalloc.h>

#define VVID_NAME	"vvid"
#define VVID_FPS	30
#define VVID_BARS	8

static const u32 vvid_formats[] = { V4L2_PIX_FMT_YUYV, V4L2_PIX_FMT_GREY };

static const struct v4l2_frmsize_discrete vvid_sizes[] = {
	{ 320, 240 }, { 640, 480 },
};

/* Luma of the 8 classic color bars (white ... black) and their chroma. */
static const u8 bar_y[VVID_BARS] = { 235, 210, 170, 145, 106, 81, 41, 16 };
static const u8 bar_u[VVID_BARS] = { 128, 16, 166, 54, 202, 90, 240, 128 };
static const u8 bar_v[VVID_BARS] = { 128, 146, 16, 34, 222, 240, 110, 128 };

/* A vb2 buffer plus the driver's list link (buf_struct_size). */
struct vvid_buffer {
	struct vb2_v4l2_buffer vb;	/* must be first */
	struct list_head list;
};

struct vvid {
	struct v4l2_device v4l2_dev;
	struct video_device vdev;
	struct vb2_queue queue;
	struct v4l2_ctrl_handler ctrls;
	/*
	 * lock: serializes all ioctls and file operations (vdev.lock and
	 * queue.lock point to it), so callbacks below need no other lock
	 * for fmt/streaming state.
	 */
	struct mutex lock;
	/* qlock: protects buf_list, shared with the capture thread. */
	spinlock_t qlock;
	struct list_head buf_list;
	struct task_struct *thread;
	struct v4l2_pix_format fmt;
	u32 sequence;
	int brightness;			/* control values, read by thread */
	bool hflip;
};

static struct vvid_buffer *to_vvid_buffer(struct vb2_v4l2_buffer *vbuf)
{
	return container_of(vbuf, struct vvid_buffer, vb);
}

/* Fill bytesperline/sizeimage for a format and size. */
static void vvid_fill_pix(struct v4l2_pix_format *pix)
{
	unsigned int bpp = pix->pixelformat == V4L2_PIX_FMT_YUYV ? 2 : 1;

	pix->field = V4L2_FIELD_NONE;
	pix->bytesperline = pix->width * bpp;
	pix->sizeimage = pix->bytesperline * pix->height;
	pix->colorspace = V4L2_COLORSPACE_SMPTE170M;
	pix->ycbcr_enc = V4L2_YCBCR_ENC_DEFAULT;
	pix->quantization = V4L2_QUANTIZATION_DEFAULT;
	pix->xfer_func = V4L2_XFER_FUNC_DEFAULT;
}

/* ------------------------------------------------------------------ */
/* The "sensor": test pattern generator and capture thread             */
/* ------------------------------------------------------------------ */

static void vvid_draw(struct vvid *vv, u8 *p)
{
	const struct v4l2_pix_format *f = &vv->fmt;
	int bright = READ_ONCE(vv->brightness) - 128;
	bool flip = READ_ONCE(vv->hflip);
	unsigned int x, y, bar, shift = vv->sequence / 8;
	u8 line[640 * 2];

	for (x = 0; x < f->width; x++) {
		unsigned int xx = flip ? f->width - 1 - x : x;
		int luma;

		bar = (xx * VVID_BARS / f->width + shift) % VVID_BARS;
		luma = clamp(bar_y[bar] + bright, 0, 255);
		if (f->pixelformat == V4L2_PIX_FMT_GREY) {
			line[x] = luma;
		} else {
			line[2 * x] = luma;
			line[2 * x + 1] = (x & 1) ? bar_v[bar] : bar_u[bar];
		}
	}
	for (y = 0; y < f->height; y++)
		memcpy(p + y * f->bytesperline, line, f->bytesperline);
}

/*
 * One frame period: take the oldest queued buffer, fill it, timestamp it
 * and give it back to user space with vb2_buffer_done(). With no buffer
 * queued the frame is dropped (sequence still counts, as hardware does).
 */
static void vvid_capture_one(struct vvid *vv)
{
	struct vvid_buffer *buf;

	spin_lock_irq(&vv->qlock);
	buf = list_first_entry_or_null(&vv->buf_list, struct vvid_buffer,
				       list);
	if (buf)
		list_del(&buf->list);
	spin_unlock_irq(&vv->qlock);

	if (buf) {
		vvid_draw(vv, vb2_plane_vaddr(&buf->vb.vb2_buf, 0));
		buf->vb.sequence = vv->sequence;
		buf->vb.field = V4L2_FIELD_NONE;
		buf->vb.vb2_buf.timestamp = ktime_get_ns();
		vb2_buffer_done(&buf->vb.vb2_buf, VB2_BUF_STATE_DONE);
	}
	vv->sequence++;
}

static int vvid_thread(void *data)
{
	struct vvid *vv = data;
	ktime_t next = ktime_get();

	set_freezable();
	while (!kthread_should_stop()) {
		vvid_capture_one(vv);
		next = ktime_add_us(next, USEC_PER_SEC / VVID_FPS);
		/* sleep until the next frame deadline (no drift) */
		while (!kthread_should_stop() && ktime_before(ktime_get(), next))
			fsleep(ktime_us_delta(next, ktime_get()) + 1);
		try_to_freeze();
	}
	return 0;
}

/* Give every queued buffer back to vb2 in @state (QUEUED or ERROR). */
static void vvid_return_all(struct vvid *vv, enum vb2_buffer_state state)
{
	struct vvid_buffer *buf, *tmp;

	spin_lock_irq(&vv->qlock);
	list_for_each_entry_safe(buf, tmp, &vv->buf_list, list) {
		list_del(&buf->list);
		vb2_buffer_done(&buf->vb.vb2_buf, state);
	}
	spin_unlock_irq(&vv->qlock);
}

/* ------------------------------------------------------------------ */
/* vb2_ops                                                             */
/* ------------------------------------------------------------------ */

/*
 * queue_setup: called by VIDIOC_REQBUFS/CREATE_BUFS. Tell vb2 how many
 * planes and how big. *nplanes != 0 means CREATE_BUFS: validate sizes[].
 */
static int vvid_queue_setup(struct vb2_queue *q, unsigned int *nbuffers,
			    unsigned int *nplanes, unsigned int sizes[],
			    struct device *alloc_devs[])
{
	struct vvid *vv = vb2_get_drv_priv(q);

	if (*nplanes)
		return sizes[0] < vv->fmt.sizeimage ? -EINVAL : 0;
	*nplanes = 1;
	sizes[0] = vv->fmt.sizeimage;
	return 0;
}

/* buf_prepare: before a buffer is queued; check its size, set payload. */
static int vvid_buf_prepare(struct vb2_buffer *vb)
{
	struct vvid *vv = vb2_get_drv_priv(vb->vb2_queue);

	if (vb2_plane_size(vb, 0) < vv->fmt.sizeimage)
		return -EINVAL;
	vb2_set_plane_payload(vb, 0, vv->fmt.sizeimage);
	return 0;
}

/* buf_queue: hand a buffer to the "hardware" (our list). Atomic-safe. */
static void vvid_buf_queue(struct vb2_buffer *vb)
{
	struct vvid *vv = vb2_get_drv_priv(vb->vb2_queue);
	struct vvid_buffer *buf = to_vvid_buffer(to_vb2_v4l2_buffer(vb));
	unsigned long flags;

	spin_lock_irqsave(&vv->qlock, flags);
	list_add_tail(&buf->list, &vv->buf_list);
	spin_unlock_irqrestore(&vv->qlock, flags);
}

/*
 * start_streaming: VIDIOC_STREAMON with at least min_queued_buffers
 * queued. On failure all buffers must be returned in QUEUED state.
 */
static int vvid_start_streaming(struct vb2_queue *q, unsigned int count)
{
	struct vvid *vv = vb2_get_drv_priv(q);

	vv->sequence = 0;
	vv->thread = kthread_run(vvid_thread, vv, "%s-cap",
				 vv->v4l2_dev.name);
	if (IS_ERR(vv->thread)) {
		int ret = PTR_ERR(vv->thread);

		vv->thread = NULL;
		vvid_return_all(vv, VB2_BUF_STATE_QUEUED);
		return ret;
	}
	return 0;
}

/* stop_streaming: stop the engine, then return every buffer as ERROR. */
static void vvid_stop_streaming(struct vb2_queue *q)
{
	struct vvid *vv = vb2_get_drv_priv(q);

	if (vv->thread) {
		kthread_stop(vv->thread);
		vv->thread = NULL;
	}
	vvid_return_all(vv, VB2_BUF_STATE_ERROR);
}

static const struct vb2_ops vvid_qops = {
	.queue_setup		= vvid_queue_setup,
	.buf_prepare		= vvid_buf_prepare,
	.buf_queue		= vvid_buf_queue,
	.start_streaming	= vvid_start_streaming,
	.stop_streaming		= vvid_stop_streaming,
};

/* ------------------------------------------------------------------ */
/* v4l2_ioctl_ops                                                      */
/* ------------------------------------------------------------------ */

static int vvid_querycap(struct file *file, void *priv,
			 struct v4l2_capability *cap)
{
	strscpy(cap->driver, VVID_NAME, sizeof(cap->driver));
	strscpy(cap->card, "SDK virtual capture", sizeof(cap->card));
	strscpy(cap->bus_info, "platform:" VVID_NAME, sizeof(cap->bus_info));
	/* device_caps come from vdev.device_caps; capabilities add DEVICE_CAPS */
	return 0;
}

static int vvid_enum_fmt(struct file *file, void *priv, struct v4l2_fmtdesc *f)
{
	if (f->index >= ARRAY_SIZE(vvid_formats))
		return -EINVAL;
	f->pixelformat = vvid_formats[f->index];	/* core fills description */
	return 0;
}

static int vvid_enum_framesizes(struct file *file, void *priv,
				struct v4l2_frmsizeenum *fs)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(vvid_formats); i++)
		if (vvid_formats[i] == fs->pixel_format)
			break;
	if (i == ARRAY_SIZE(vvid_formats) || fs->index >= ARRAY_SIZE(vvid_sizes))
		return -EINVAL;
	fs->type = V4L2_FRMSIZE_TYPE_DISCRETE;
	fs->discrete = vvid_sizes[fs->index];
	return 0;
}

static int vvid_g_fmt(struct file *file, void *priv, struct v4l2_format *f)
{
	struct vvid *vv = video_drvdata(file);

	f->fmt.pix = vv->fmt;
	return 0;
}

/* try_fmt: never fails; adjust the request to the closest supported one. */
static int vvid_try_fmt(struct file *file, void *priv, struct v4l2_format *f)
{
	struct v4l2_pix_format *pix = &f->fmt.pix;
	const struct v4l2_frmsize_discrete *sz;

	if (pix->pixelformat != V4L2_PIX_FMT_GREY)
		pix->pixelformat = V4L2_PIX_FMT_YUYV;
	sz = v4l2_find_nearest_size(vvid_sizes, ARRAY_SIZE(vvid_sizes),
				    width, height, pix->width, pix->height);
	pix->width = sz->width;
	pix->height = sz->height;
	vvid_fill_pix(pix);
	return 0;
}

/* s_fmt: refused while buffers are allocated (their size is fixed). */
static int vvid_s_fmt(struct file *file, void *priv, struct v4l2_format *f)
{
	struct vvid *vv = video_drvdata(file);
	int ret;

	if (vb2_is_busy(&vv->queue))
		return -EBUSY;
	ret = vvid_try_fmt(file, priv, f);
	if (ret)
		return ret;
	vv->fmt = f->fmt.pix;
	return 0;
}

/* One input, a "camera". Mandatory for capture devices. */
static int vvid_enum_input(struct file *file, void *priv,
			   struct v4l2_input *inp)
{
	if (inp->index)
		return -EINVAL;
	inp->type = V4L2_INPUT_TYPE_CAMERA;
	strscpy(inp->name, "Test pattern", sizeof(inp->name));
	return 0;
}

static int vvid_g_input(struct file *file, void *priv, unsigned int *i)
{
	*i = 0;
	return 0;
}

static int vvid_s_input(struct file *file, void *priv, unsigned int i)
{
	return i ? -EINVAL : 0;
}

static const struct v4l2_ioctl_ops vvid_ioctl_ops = {
	.vidioc_querycap		= vvid_querycap,
	.vidioc_enum_fmt_vid_cap	= vvid_enum_fmt,
	.vidioc_g_fmt_vid_cap		= vvid_g_fmt,
	.vidioc_try_fmt_vid_cap		= vvid_try_fmt,
	.vidioc_s_fmt_vid_cap		= vvid_s_fmt,
	.vidioc_enum_framesizes		= vvid_enum_framesizes,
	.vidioc_enum_input		= vvid_enum_input,
	.vidioc_g_input			= vvid_g_input,
	.vidioc_s_input			= vvid_s_input,
	/* buffer ioctls: all implemented by videobuf2 */
	.vidioc_reqbufs			= vb2_ioctl_reqbufs,
	.vidioc_create_bufs		= vb2_ioctl_create_bufs,
	.vidioc_prepare_buf		= vb2_ioctl_prepare_buf,
	.vidioc_querybuf		= vb2_ioctl_querybuf,
	.vidioc_qbuf			= vb2_ioctl_qbuf,
	.vidioc_dqbuf			= vb2_ioctl_dqbuf,
	.vidioc_expbuf			= vb2_ioctl_expbuf,
	.vidioc_streamon		= vb2_ioctl_streamon,
	.vidioc_streamoff		= vb2_ioctl_streamoff,
	/* control events (VIDIOC_SUBSCRIBE_EVENT V4L2_EVENT_CTRL) */
	.vidioc_log_status		= v4l2_ctrl_log_status,
	.vidioc_subscribe_event		= v4l2_ctrl_subscribe_event,
	.vidioc_unsubscribe_event	= v4l2_event_unsubscribe,
};

/* File operations: v4l2_fh for events/priority, vb2 for the rest. */
static const struct v4l2_file_operations vvid_fops = {
	.owner		= THIS_MODULE,
	.open		= v4l2_fh_open,
	.release	= vb2_fop_release,
	.read		= vb2_fop_read,
	.poll		= vb2_fop_poll,
	.mmap		= vb2_fop_mmap,
	.unlocked_ioctl	= video_ioctl2,
};

/* ------------------------------------------------------------------ */
/* Controls                                                            */
/* ------------------------------------------------------------------ */

/*
 * s_ctrl: the core has validated the value and holds the handler lock.
 * Real hardware writes a sensor register here (over I2C: may sleep).
 */
static int vvid_s_ctrl(struct v4l2_ctrl *ctrl)
{
	struct vvid *vv = container_of(ctrl->handler, struct vvid, ctrls);

	switch (ctrl->id) {
	case V4L2_CID_BRIGHTNESS:
		WRITE_ONCE(vv->brightness, ctrl->val);
		return 0;
	case V4L2_CID_HFLIP:
		WRITE_ONCE(vv->hflip, ctrl->val);
		return 0;
	}
	return -EINVAL;
}

static const struct v4l2_ctrl_ops vvid_ctrl_ops = {
	.s_ctrl = vvid_s_ctrl,
};

/* ------------------------------------------------------------------ */
/* probe / remove                                                      */
/* ------------------------------------------------------------------ */

/* Last reference to the v4l2_device gone (device unbound, files closed). */
static void vvid_release(struct v4l2_device *v4l2_dev)
{
	struct vvid *vv = container_of(v4l2_dev, struct vvid, v4l2_dev);

	v4l2_ctrl_handler_free(&vv->ctrls);
	v4l2_device_unregister(&vv->v4l2_dev);
	mutex_destroy(&vv->lock);
	kfree(vv);
}

static int vvid_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct video_device *vdev;
	struct vb2_queue *q;
	struct vvid *vv;
	int ret;

	vv = kzalloc(sizeof(*vv), GFP_KERNEL);
	if (!vv)
		return -ENOMEM;
	mutex_init(&vv->lock);
	spin_lock_init(&vv->qlock);
	INIT_LIST_HEAD(&vv->buf_list);
	vv->fmt.width = 640;
	vv->fmt.height = 480;
	vv->fmt.pixelformat = V4L2_PIX_FMT_YUYV;
	vvid_fill_pix(&vv->fmt);

	ret = v4l2_device_register(dev, &vv->v4l2_dev);
	if (ret) {
		kfree(vv);
		return ret;
	}
	vv->v4l2_dev.release = vvid_release;	/* from now on: put to free */

	/* Controls: created, then applied once to set the initial values. */
	v4l2_ctrl_handler_init(&vv->ctrls, 2);
	v4l2_ctrl_new_std(&vv->ctrls, &vvid_ctrl_ops, V4L2_CID_BRIGHTNESS,
			  0, 255, 1, 128);
	v4l2_ctrl_new_std(&vv->ctrls, &vvid_ctrl_ops, V4L2_CID_HFLIP,
			  0, 1, 1, 0);
	if (vv->ctrls.error) {
		ret = vv->ctrls.error;
		goto err_put;
	}
	vv->v4l2_dev.ctrl_handler = &vv->ctrls;
	v4l2_ctrl_handler_setup(&vv->ctrls);

	/* The buffer queue. */
	q = &vv->queue;
	q->type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
	q->io_modes = VB2_MMAP | VB2_USERPTR | VB2_DMABUF | VB2_READ;
	q->drv_priv = vv;
	q->buf_struct_size = sizeof(struct vvid_buffer);
	q->ops = &vvid_qops;
	q->mem_ops = &vb2_vmalloc_memops;
	q->timestamp_flags = V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC;
	q->min_queued_buffers = 1;	/* STREAMON waits for 1 queued buf */
	q->lock = &vv->lock;
	q->dev = dev;
	ret = vb2_queue_init(q);
	if (ret)
		goto err_put;

	/* The device node. */
	vdev = &vv->vdev;
	strscpy(vdev->name, "SDK vvid", sizeof(vdev->name));
	vdev->v4l2_dev = &vv->v4l2_dev;
	vdev->fops = &vvid_fops;
	vdev->ioctl_ops = &vvid_ioctl_ops;
	vdev->release = video_device_release_empty;	/* embedded */
	vdev->lock = &vv->lock;
	vdev->queue = q;
	vdev->device_caps = V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_STREAMING |
			    V4L2_CAP_READWRITE;
	video_set_drvdata(vdev, vv);

	ret = video_register_device(vdev, VFL_TYPE_VIDEO, -1);
	if (ret)
		goto err_put;

	platform_set_drvdata(pdev, vv);
	dev_info(dev, "registered %s\n", video_device_node_name(vdev));
	return 0;

err_put:
	v4l2_device_put(&vv->v4l2_dev);	/* calls vvid_release */
	return ret;
}

/*
 * remove: unregister the node (stops streaming, wakes up waiters); the
 * memory goes when the last open file handle is closed.
 */
static void vvid_remove(struct platform_device *pdev)
{
	struct vvid *vv = platform_get_drvdata(pdev);

	vb2_video_unregister_device(&vv->vdev);
	v4l2_device_disconnect(&vv->v4l2_dev);
	v4l2_device_put(&vv->v4l2_dev);
}

static const struct platform_device_id vvid_ids[] = {
	{ .name = VVID_NAME },
	{ }
};
MODULE_DEVICE_TABLE(platform, vvid_ids);

static struct platform_driver vvid_driver = {
	.probe		= vvid_probe,
	.remove		= vvid_remove,
	.id_table	= vvid_ids,
	.driver		= {
		.name	= VVID_NAME,
	},
};

/* Virtual device: the module instantiates it (like vivid). */
static struct platform_device *vvid_pdev;

static int __init vvid_init(void)
{
	int ret;

	ret = platform_driver_register(&vvid_driver);
	if (ret)
		return ret;
	vvid_pdev = platform_device_register_simple(VVID_NAME,
						    PLATFORM_DEVID_NONE,
						    NULL, 0);
	if (IS_ERR(vvid_pdev)) {
		platform_driver_unregister(&vvid_driver);
		return PTR_ERR(vvid_pdev);
	}
	return 0;
}

static void __exit vvid_exit(void)
{
	platform_device_unregister(vvid_pdev);
	platform_driver_unregister(&vvid_driver);
}

module_init(vvid_init);
module_exit(vvid_exit);

MODULE_DESCRIPTION("SDK template: minimal V4L2 capture driver (vb2 vmalloc)");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
