# 61-drm: a minimal atomic KMS driver

- `vdrm.c`: platform driver with one primary plane (XRGB8888), one CRTC, one
  virtual encoder and one always-connected virtual connector (modes without
  EDID, 1024x768 preferred). GEM shmem helpers give dumb buffers; the plane
  update "scans out" the framebuffer through the shadow-plane vmap and
  checksums it (sysfs `scanout`); vblanks come from the DRM vblank timer
  helpers (sysfs `vblanks`), which also complete page-flip events.
  `devm_drm_dev_alloc` + `drmm_*`, unplug-safe remove, suspend/resume helpers.
- `user/kmstest.c`: dumb buffers, ADDFB2, SETCRTC, PAGE_FLIP + events with the
  raw ioctls (no libdrm/modetest needed).
- Real hardware: GEM DMA helpers (`DRM_GEM_DMA_DRIVER_OPS`) for scanout from
  contiguous memory, program the plane address and timings, real vblank IRQ,
  EDID over DDC; bridges/panels through `drm_bridge` and `drm_panel`.
  Compare with drivers/gpu/drm/vkms (same idea, complete) and tiny/bochs.c.
