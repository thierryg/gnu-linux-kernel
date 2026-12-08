// SPDX-License-Identifier: GPL-2.0
/*
 * vdrm.c - SDK template: a minimal atomic KMS display driver.
 *
 * Pipeline (one of each object, as on a simple display controller):
 *
 *   framebuffer (GEM shmem) -> primary plane -> CRTC -> encoder -> connector
 *
 * - GEM: shmem helpers (DRM_GEM_SHMEM_DRIVER_OPS): dumb buffers are
 *   shmem-backed, mmap-able, vmap-able; no VRAM.
 * - Plane: XRGB8888 only; the "scanout engine" (atomic_update) reads the
 *   framebuffer through the shadow-plane vmap and computes a checksum of
 *   the visible image, exported in sysfs (scanout).
 * - CRTC: vblank interrupts are simulated by the DRM vblank timer helpers
 *   (an hrtimer per CRTC that calls drm_crtc_handle_vblank()), which also
 *   deliver page-flip completion events.
 * - Connector: always connected, modes generated without EDID.
 *
 * Everything is allocated with devm_drm_dev_alloc()/drmm_* so the objects
 * live as long as the drm_device (open file handles included), not as
 * long as the bound platform device.
 *
 * Real hardware: map registers in probe, program the plane address
 * (drm_fb_dma_get_gem_addr() with GEM DMA helpers) in atomic_update,
 * timings in atomic_enable / mode_set_nofb, call drm_crtc_handle_vblank()
 * from the real vblank interrupt, read EDID over DDC (drm_edid_read_ddc).
 */
#include <linux/iosys-map.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/spinlock.h>
#include <drm/drm_atomic.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_drv.h>
#include <drm/drm_edid.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_gem_atomic_helper.h>
#include <drm/drm_gem_framebuffer_helper.h>
#include <drm/drm_gem_shmem_helper.h>
#include <drm/drm_managed.h>
#include <drm/drm_modeset_helper.h>
#include <drm/drm_modeset_helper_vtables.h>
#include <drm/drm_print.h>
#include <drm/drm_probe_helper.h>
#include <drm/drm_vblank.h>
#include <drm/drm_vblank_helper.h>

#define VDRM_NAME	"vdrm"
#define VDRM_MAX_W	1920
#define VDRM_MAX_H	1080

struct vdrm {
	struct drm_device drm;		/* first: devm_drm_dev_alloc() */
	struct drm_plane primary;
	struct drm_crtc crtc;
	struct drm_encoder encoder;
	struct drm_connector connector;

	spinlock_t stats_lock;		/* protects the scanout statistics */
	unsigned int updates;		/* plane updates ("frames latched") */
	u32 checksum;			/* sum of the visible pixels       */
	u32 pixel0;			/* top-left pixel                   */
	unsigned int width, height;
	unsigned int vblanks;		/* simulated vblank interrupts      */
};

static struct vdrm *to_vdrm(struct drm_device *drm)
{
	return container_of(drm, struct vdrm, drm);
}

/* ------------------------------------------------------------------ */
/* Plane                                                               */
/* ------------------------------------------------------------------ */

static const u32 vdrm_formats[] = { DRM_FORMAT_XRGB8888 };

/*
 * atomic_check: validate the new plane state against the CRTC. No
 * scaling, no positioning: the plane must cover the whole CRTC.
 */
static int vdrm_plane_atomic_check(struct drm_plane *plane,
				   struct drm_atomic_commit *state)
{
	struct drm_plane_state *ps = drm_atomic_get_new_plane_state(state, plane);
	struct drm_crtc_state *cs = NULL;

	if (ps->crtc)
		cs = drm_atomic_get_new_crtc_state(state, ps->crtc);
	return drm_atomic_helper_check_plane_state(ps, cs,
						   DRM_PLANE_NO_SCALING,
						   DRM_PLANE_NO_SCALING,
						   false, false);
}

/*
 * atomic_update: latch the new framebuffer. The shadow-plane helpers have
 * vmapped it in begin_fb_access, so data[0] is a kernel pointer to the
 * pixels. Our "scanout engine" checksums the visible image.
 */
static void vdrm_plane_atomic_update(struct drm_plane *plane,
				     struct drm_atomic_commit *state)
{
	struct vdrm *vd = to_vdrm(plane->dev);
	struct drm_plane_state *ps = plane->state;
	struct drm_shadow_plane_state *sps = to_drm_shadow_plane_state(ps);
	struct drm_framebuffer *fb = ps->fb;
	const u8 *base;
	unsigned int x, y, w, h;
	u32 sum = 0;

	if (!fb || !ps->visible)
		return;

	base = sps->data[0].vaddr;	/* shmem: system memory */
	w = drm_rect_width(&ps->dst);
	h = drm_rect_height(&ps->dst);
	for (y = 0; y < h; y++) {
		const u32 *line = (const u32 *)(base + y * fb->pitches[0]);

		for (x = 0; x < w; x++)
			sum += line[x];
	}

	spin_lock(&vd->stats_lock);
	vd->updates++;
	vd->checksum = sum;
	vd->pixel0 = *(const u32 *)base;
	vd->width = w;
	vd->height = h;
	spin_unlock(&vd->stats_lock);
}

static const struct drm_plane_helper_funcs vdrm_plane_helper_funcs = {
	DRM_GEM_SHADOW_PLANE_HELPER_FUNCS,	/* vmap/vunmap around update */
	.atomic_check	= vdrm_plane_atomic_check,
	.atomic_update	= vdrm_plane_atomic_update,
};

static const struct drm_plane_funcs vdrm_plane_funcs = {
	.update_plane	= drm_atomic_helper_update_plane,
	.disable_plane	= drm_atomic_helper_disable_plane,
	.destroy	= drm_plane_cleanup,	/* no drmm_ plane init */
	DRM_GEM_SHADOW_PLANE_FUNCS,		/* reset/duplicate/destroy */
};

/* ------------------------------------------------------------------ */
/* CRTC                                                                */
/* ------------------------------------------------------------------ */

/* atomic_check: an enabled CRTC needs its primary plane. */
static int vdrm_crtc_atomic_check(struct drm_crtc *crtc,
				  struct drm_atomic_commit *state)
{
	struct drm_crtc_state *cs = drm_atomic_get_new_crtc_state(state, crtc);

	if (!cs->enable)
		return 0;
	return drm_atomic_helper_check_crtc_primary_plane(cs);
}

/*
 * atomic_enable: program the timings and start scanning out. Real
 * hardware programs crtc->state->adjusted_mode here; the vblank helper
 * starts the vblank timer at the mode's refresh rate.
 */
static void vdrm_crtc_atomic_enable(struct drm_crtc *crtc,
				    struct drm_atomic_commit *state)
{
	const struct drm_display_mode *m = &crtc->state->adjusted_mode;

	drm_dbg_kms(crtc->dev, "enable %dx%d@%d\n", m->hdisplay, m->vdisplay,
		    drm_mode_vrefresh(m));
	drm_crtc_vblank_atomic_enable(crtc, state);
}

/* atomic_disable: stop the vblank timer, then the scanout. */
static void vdrm_crtc_atomic_disable(struct drm_crtc *crtc,
				     struct drm_atomic_commit *state)
{
	drm_crtc_vblank_atomic_disable(crtc, state);
	drm_dbg_kms(crtc->dev, "disable\n");
}

/*
 * handle_vblank_timeout: called by the vblank timer (hrtimer, hard IRQ
 * context) at each simulated vblank. Here: count them. Return true to
 * let the helper call drm_crtc_handle_vblank() (events, counters).
 */
static bool vdrm_crtc_handle_vblank_timeout(struct drm_crtc *crtc)
{
	struct vdrm *vd = to_vdrm(crtc->dev);

	WRITE_ONCE(vd->vblanks, vd->vblanks + 1);
	return drm_crtc_handle_vblank(crtc);
}

static const struct drm_crtc_helper_funcs vdrm_crtc_helper_funcs = {
	.atomic_check		= vdrm_crtc_atomic_check,
	/* arms the page-flip event for the next vblank */
	.atomic_flush		= drm_crtc_vblank_atomic_flush,
	.atomic_enable		= vdrm_crtc_atomic_enable,
	.atomic_disable		= vdrm_crtc_atomic_disable,
	.handle_vblank_timeout	= vdrm_crtc_handle_vblank_timeout,
};

static const struct drm_crtc_funcs vdrm_crtc_funcs = {
	.reset			= drm_atomic_helper_crtc_reset,
	.set_config		= drm_atomic_helper_set_config,
	.page_flip		= drm_atomic_helper_page_flip,
	.atomic_duplicate_state	= drm_atomic_helper_crtc_duplicate_state,
	.atomic_destroy_state	= drm_atomic_helper_crtc_destroy_state,
	DRM_CRTC_VBLANK_TIMER_FUNCS,	/* enable/disable_vblank, timestamp */
};

/* ------------------------------------------------------------------ */
/* Connector                                                           */
/* ------------------------------------------------------------------ */

/*
 * get_modes: no EDID on a virtual output, so generate the standard
 * (DMT) modes up to the maximum size and mark 1024x768 as preferred.
 */
static int vdrm_connector_get_modes(struct drm_connector *connector)
{
	int count;

	count = drm_add_modes_noedid(connector, VDRM_MAX_W, VDRM_MAX_H);
	drm_set_preferred_mode(connector, 1024, 768);
	return count;
}

static const struct drm_connector_helper_funcs vdrm_connector_helper_funcs = {
	.get_modes = vdrm_connector_get_modes,
};

static const struct drm_connector_funcs vdrm_connector_funcs = {
	.fill_modes		= drm_helper_probe_single_connector_modes,
	.reset			= drm_atomic_helper_connector_reset,
	.atomic_duplicate_state	= drm_atomic_helper_connector_duplicate_state,
	.atomic_destroy_state	= drm_atomic_helper_connector_destroy_state,
};

/* ------------------------------------------------------------------ */
/* Device                                                              */
/* ------------------------------------------------------------------ */

static const struct drm_mode_config_funcs vdrm_mode_config_funcs = {
	.fb_create	= drm_gem_fb_create_with_dirty,	/* ADDFB2 */
	.atomic_check	= drm_atomic_helper_check,
	.atomic_commit	= drm_atomic_helper_commit,
};

DEFINE_DRM_GEM_FOPS(vdrm_fops);

static const struct drm_driver vdrm_driver = {
	.driver_features	= DRIVER_GEM | DRIVER_MODESET | DRIVER_ATOMIC,
	.fops			= &vdrm_fops,
	DRM_GEM_SHMEM_DRIVER_OPS,	/* dumb_create, prime import */
	.name			= VDRM_NAME,
	.desc			= "SDK virtual KMS display",
	.major			= 1,
	.minor			= 0,
};

/* Build the KMS object graph. drmm_: freed with the drm_device. */
static int vdrm_modeset_init(struct vdrm *vd)
{
	struct drm_device *drm = &vd->drm;
	int ret;

	ret = drmm_mode_config_init(drm);
	if (ret)
		return ret;
	drm->mode_config.min_width = 64;
	drm->mode_config.min_height = 64;
	drm->mode_config.max_width = VDRM_MAX_W;
	drm->mode_config.max_height = VDRM_MAX_H;
	drm->mode_config.preferred_depth = 24;
	drm->mode_config.funcs = &vdrm_mode_config_funcs;

	ret = drm_universal_plane_init(drm, &vd->primary, 0, &vdrm_plane_funcs,
				       vdrm_formats, ARRAY_SIZE(vdrm_formats),
				       NULL, DRM_PLANE_TYPE_PRIMARY, NULL);
	if (ret)
		return ret;
	drm_plane_helper_add(&vd->primary, &vdrm_plane_helper_funcs);

	ret = drmm_crtc_init_with_planes(drm, &vd->crtc, &vd->primary, NULL,
					 &vdrm_crtc_funcs, NULL);
	if (ret)
		return ret;
	drm_crtc_helper_add(&vd->crtc, &vdrm_crtc_helper_funcs);

	ret = drmm_encoder_init(drm, &vd->encoder, NULL,
				DRM_MODE_ENCODER_VIRTUAL, NULL);
	if (ret)
		return ret;
	vd->encoder.possible_crtcs = drm_crtc_mask(&vd->crtc);

	ret = drmm_connector_init(drm, &vd->connector, &vdrm_connector_funcs,
				  DRM_MODE_CONNECTOR_VIRTUAL, NULL);
	if (ret)
		return ret;
	drm_connector_helper_add(&vd->connector, &vdrm_connector_helper_funcs);
	ret = drm_connector_attach_encoder(&vd->connector, &vd->encoder);
	if (ret)
		return ret;

	/* One CRTC with vblank support (needed for page-flip events). */
	ret = drm_vblank_init(drm, 1);
	if (ret)
		return ret;

	drm_mode_config_reset(drm);	/* initial (all off) atomic state */
	return 0;
}

/* sysfs: /sys/bus/platform/devices/vdrm/scanout (read-only) */
static ssize_t scanout_show(struct device *dev, struct device_attribute *attr,
			    char *buf)
{
	struct vdrm *vd = to_vdrm(dev_get_drvdata(dev));
	ssize_t n;

	spin_lock_irq(&vd->stats_lock);
	n = sysfs_emit(buf, "updates %u size %ux%u pixel0 %08x checksum %08x\n",
		       vd->updates, vd->width, vd->height, vd->pixel0,
		       vd->checksum);
	spin_unlock_irq(&vd->stats_lock);
	return n;
}
static DEVICE_ATTR_RO(scanout);

static ssize_t vblanks_show(struct device *dev, struct device_attribute *attr,
			    char *buf)
{
	struct vdrm *vd = to_vdrm(dev_get_drvdata(dev));

	return sysfs_emit(buf, "%u\n", READ_ONCE(vd->vblanks));
}
static DEVICE_ATTR_RO(vblanks);

static struct attribute *vdrm_attrs[] = {
	&dev_attr_scanout.attr,
	&dev_attr_vblanks.attr,
	NULL
};
ATTRIBUTE_GROUPS(vdrm);

static int vdrm_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct vdrm *vd;
	int ret;

	/* drm_device embedded in our struct; released by drm (drmm). */
	vd = devm_drm_dev_alloc(dev, &vdrm_driver, struct vdrm, drm);
	if (IS_ERR(vd))
		return PTR_ERR(vd);
	spin_lock_init(&vd->stats_lock);
	platform_set_drvdata(pdev, &vd->drm);

	/* GEM shmem buffers are never DMA'd here; real HW sets its mask. */
	ret = dma_coerce_mask_and_coherent(dev, DMA_BIT_MASK(64));
	if (ret)
		return ret;

	ret = vdrm_modeset_init(vd);
	if (ret)
		return dev_err_probe(dev, ret, "modeset init failed\n");

	/* Last: creates /dev/dri/cardN (and renderD if DRIVER_RENDER). */
	ret = drm_dev_register(&vd->drm, 0);
	if (ret)
		return dev_err_probe(dev, ret, "cannot register drm device\n");

	drm_info(&vd->drm, "initialized %s on minor %d\n", vdrm_driver.desc,
		 vd->drm.primary->index);
	return 0;
}

/*
 * remove: unplug first (new ioctls fail with -ENODEV, existing file
 * handles keep the drm_device alive), then turn the display off.
 */
static void vdrm_remove(struct platform_device *pdev)
{
	struct drm_device *drm = platform_get_drvdata(pdev);

	drm_dev_unplug(drm);
	drm_atomic_helper_shutdown(drm);
}

/* shutdown/kexec: leave the display off. */
static void vdrm_shutdown(struct platform_device *pdev)
{
	drm_atomic_helper_shutdown(platform_get_drvdata(pdev));
}

/* System sleep: save the atomic state and disable; restore on resume. */
static int vdrm_suspend(struct device *dev)
{
	return drm_mode_config_helper_suspend(dev_get_drvdata(dev));
}

static int vdrm_resume(struct device *dev)
{
	return drm_mode_config_helper_resume(dev_get_drvdata(dev));
}

static DEFINE_SIMPLE_DEV_PM_OPS(vdrm_pm_ops, vdrm_suspend, vdrm_resume);

static const struct platform_device_id vdrm_ids[] = {
	{ .name = VDRM_NAME },
	{ }
};
MODULE_DEVICE_TABLE(platform, vdrm_ids);

static struct platform_driver vdrm_platform_driver = {
	.probe		= vdrm_probe,
	.remove		= vdrm_remove,
	.shutdown	= vdrm_shutdown,
	.id_table	= vdrm_ids,
	.driver		= {
		.name		= VDRM_NAME,
		.pm		= pm_sleep_ptr(&vdrm_pm_ops),
		.dev_groups	= vdrm_groups,
	},
};

/* Virtual device: the module instantiates it (like vkms). */
static struct platform_device *vdrm_pdev;

static int __init vdrm_init(void)
{
	int ret;

	ret = platform_driver_register(&vdrm_platform_driver);
	if (ret)
		return ret;
	vdrm_pdev = platform_device_register_simple(VDRM_NAME,
						    PLATFORM_DEVID_NONE,
						    NULL, 0);
	if (IS_ERR(vdrm_pdev)) {
		platform_driver_unregister(&vdrm_platform_driver);
		return PTR_ERR(vdrm_pdev);
	}
	return 0;
}

static void __exit vdrm_exit(void)
{
	platform_device_unregister(vdrm_pdev);
	platform_driver_unregister(&vdrm_platform_driver);
}

module_init(vdrm_init);
module_exit(vdrm_exit);

MODULE_DESCRIPTION("SDK template: minimal atomic KMS driver (GEM shmem)");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
