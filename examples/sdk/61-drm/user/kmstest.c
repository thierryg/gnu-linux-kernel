// SPDX-License-Identifier: BSD-3-Clause
/*
 * kmstest.c - KMS modeset and page flips with the raw DRM ioctls (what
 * libdrm and modetest do underneath), no library needed.
 *
 *   kmstest /dev/dri/cardN
 *
 * VERSION, GET_CAP(DUMB_BUFFER), MODE_GETRESOURCES, MODE_GETCONNECTOR,
 * MODE_CREATE_DUMB + MODE_MAP_DUMB + mmap, MODE_ADDFB2, MODE_SETCRTC
 * (legacy modeset, run through the atomic helpers by the kernel),
 * MODE_PAGE_FLIP with an event read from the fd, MODE_GETCRTC,
 * then SETCRTC(off), RMFB, DESTROY_DUMB.
 * For each buffer it prints the checksum the driver should compute.
 */
#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

static int fd;

static void xioctl(unsigned long req, void *arg, const char *name)
{
	int r;

	do
		r = ioctl(fd, req, arg);
	while (r < 0 && (errno == EINTR || errno == EAGAIN));
	if (r < 0) {
		perror(name);
		exit(1);
	}
}

struct buf {
	uint32_t handle, pitch, fb_id;
	uint64_t size;
	uint32_t *map;
};

static void create_buf(struct buf *b, uint32_t w, uint32_t h, uint32_t color)
{
	struct drm_mode_create_dumb cd = { .width = w, .height = h, .bpp = 32 };
	struct drm_mode_map_dumb md = { 0 };
	struct drm_mode_fb_cmd2 fb = { 0 };
	uint32_t x, y, sum = 0;

	xioctl(DRM_IOCTL_MODE_CREATE_DUMB, &cd, "MODE_CREATE_DUMB");
	b->handle = cd.handle;
	b->pitch = cd.pitch;
	b->size = cd.size;
	md.handle = cd.handle;
	xioctl(DRM_IOCTL_MODE_MAP_DUMB, &md, "MODE_MAP_DUMB");
	b->map = mmap(NULL, b->size, PROT_READ | PROT_WRITE, MAP_SHARED, fd,
		      md.offset);
	if (b->map == MAP_FAILED) {
		perror("mmap");
		exit(1);
	}
	/* a horizontal gradient tinted by @color */
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++) {
			uint32_t px = color | (x * 255 / w);

			b->map[y * (b->pitch / 4) + x] = px;
			sum += px;
		}

	fb.width = w;
	fb.height = h;
	fb.pixel_format = DRM_FORMAT_XRGB8888;
	fb.handles[0] = b->handle;
	fb.pitches[0] = b->pitch;
	xioctl(DRM_IOCTL_MODE_ADDFB2, &fb, "MODE_ADDFB2");
	b->fb_id = fb.fb_id;
	printf("dumb buffer handle %u pitch %u size %llu -> fb %u, "
	       "expected checksum %08x\n", b->handle, b->pitch,
	       (unsigned long long)b->size, b->fb_id, sum);
}

static void destroy_buf(struct buf *b)
{
	struct drm_mode_destroy_dumb dd = { .handle = b->handle };

	munmap(b->map, b->size);
	xioctl(DRM_IOCTL_MODE_RMFB, &b->fb_id, "MODE_RMFB");
	xioctl(DRM_IOCTL_MODE_DESTROY_DUMB, &dd, "MODE_DESTROY_DUMB");
}

/* Wait for the page-flip event; return its timestamp in microseconds. */
static uint64_t wait_flip(void)
{
	struct pollfd p = { .fd = fd, .events = POLLIN };
	char ev[256];
	struct drm_event_vblank *vb = (struct drm_event_vblank *)ev;
	ssize_t n;

	if (poll(&p, 1, 1000) != 1) {
		fprintf(stderr, "no page-flip event\n");
		exit(1);
	}
	n = read(fd, ev, sizeof(ev));
	if (n < (ssize_t)sizeof(*vb) || vb->base.type != DRM_EVENT_FLIP_COMPLETE) {
		fprintf(stderr, "unexpected event\n");
		exit(1);
	}
	printf("  flip complete: sequence %u crtc %u user_data %llu\n",
	       vb->sequence, vb->crtc_id, (unsigned long long)vb->user_data);
	return vb->tv_sec * 1000000ULL + vb->tv_usec;
}

int main(int argc, char **argv)
{
	char name[64] = "", desc[128] = "";
	struct drm_version ver = {
		.name = name, .name_len = sizeof(name) - 1,
		.desc = desc, .desc_len = sizeof(desc) - 1,
	};
	struct drm_get_cap cap = { .capability = DRM_CAP_DUMB_BUFFER };
	struct drm_mode_card_res res = { 0 };
	struct drm_mode_get_connector conn = { 0 };
	struct drm_mode_modeinfo *modes, mode;
	struct drm_mode_crtc crtc = { 0 };
	struct drm_mode_crtc_page_flip flip = { 0 };
	uint32_t crtc_ids[4], conn_ids[4], enc_ids[4], fb_ids[4];
	struct buf a, b;
	uint64_t t0, t1;
	unsigned int i, pick = 0;

	if (argc != 2) {
		fprintf(stderr, "usage: %s /dev/dri/cardN\n", argv[0]);
		return 2;
	}
	fd = open(argv[1], O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		perror(argv[1]);
		return 1;
	}
	xioctl(DRM_IOCTL_VERSION, &ver, "VERSION");
	printf("driver %s %d.%d.%d \"%s\"\n", name, ver.version_major,
	       ver.version_minor, ver.version_patchlevel, desc);
	xioctl(DRM_IOCTL_GET_CAP, &cap, "GET_CAP");
	printf("DRM_CAP_DUMB_BUFFER = %llu\n", (unsigned long long)cap.value);

	/* Resources: two calls, first for the counts, then for the arrays. */
	xioctl(DRM_IOCTL_MODE_GETRESOURCES, &res, "MODE_GETRESOURCES");
	if (res.count_crtcs > 4 || res.count_connectors > 4 ||
	    res.count_encoders > 4 || res.count_fbs > 4) {
		fprintf(stderr, "too many objects\n");
		return 1;
	}
	res.crtc_id_ptr = (uintptr_t)crtc_ids;
	res.connector_id_ptr = (uintptr_t)conn_ids;
	res.encoder_id_ptr = (uintptr_t)enc_ids;
	res.fb_id_ptr = (uintptr_t)fb_ids;
	xioctl(DRM_IOCTL_MODE_GETRESOURCES, &res, "MODE_GETRESOURCES");
	printf("resources: %u crtc(s) [%u], %u encoder(s) [%u], "
	       "%u connector(s) [%u], size %ux%u..%ux%u\n",
	       res.count_crtcs, crtc_ids[0], res.count_encoders, enc_ids[0],
	       res.count_connectors, conn_ids[0], res.min_width,
	       res.min_height, res.max_width, res.max_height);

	/* Connector: the first call probes it (fill_modes -> get_modes). */
	conn.connector_id = conn_ids[0];
	xioctl(DRM_IOCTL_MODE_GETCONNECTOR, &conn, "MODE_GETCONNECTOR");
	modes = calloc(conn.count_modes, sizeof(*modes));
	conn.modes_ptr = (uintptr_t)modes;
	conn.count_props = 0;
	conn.count_encoders = 0;
	xioctl(DRM_IOCTL_MODE_GETCONNECTOR, &conn, "MODE_GETCONNECTOR");
	printf("connector %u: type %u status %s, %u modes:", conn.connector_id,
	       conn.connector_type,
	       conn.connection == 1 ? "connected" : "disconnected",
	       conn.count_modes);
	for (i = 0; i < conn.count_modes; i++) {
		if (i < 6)
			printf(" %s%s", modes[i].name,
			       modes[i].type & DRM_MODE_TYPE_PREFERRED ? "*" : "");
		if (modes[i].type & DRM_MODE_TYPE_PREFERRED)
			pick = i;
	}
	printf(" ...\n");
	mode = modes[pick];
	printf("using mode %s %u Hz (clock %u kHz, htotal %u, vtotal %u)\n",
	       mode.name, mode.vrefresh, mode.clock, mode.htotal, mode.vtotal);

	create_buf(&a, mode.hdisplay, mode.vdisplay, 0x00ff0000);
	create_buf(&b, mode.hdisplay, mode.vdisplay, 0x0000ff00);

	/* Legacy modeset: CRTC + connector + mode + fb in one call. */
	crtc.crtc_id = crtc_ids[0];
	crtc.fb_id = a.fb_id;
	crtc.set_connectors_ptr = (uintptr_t)conn_ids;
	crtc.count_connectors = 1;
	crtc.mode = mode;
	crtc.mode_valid = 1;
	xioctl(DRM_IOCTL_MODE_SETCRTC, &crtc, "MODE_SETCRTC");
	printf("SETCRTC crtc %u fb %u: ok\n", crtc.crtc_id, a.fb_id);

	/* Page flips: alternate the buffers, measure the vblank period. */
	flip.crtc_id = crtc_ids[0];
	flip.flags = DRM_MODE_PAGE_FLIP_EVENT;
	t0 = 0;
	for (i = 0; i < 4; i++) {
		flip.fb_id = i & 1 ? a.fb_id : b.fb_id;
		flip.user_data = i;
		xioctl(DRM_IOCTL_MODE_PAGE_FLIP, &flip, "MODE_PAGE_FLIP");
		printf("PAGE_FLIP to fb %u\n", flip.fb_id);
		t1 = wait_flip();
		if (t0)
			printf("  %.1f ms since previous flip\n",
			       (t1 - t0) / 1000.0);
		t0 = t1;
	}

	memset(&crtc, 0, sizeof(crtc));
	crtc.crtc_id = crtc_ids[0];
	xioctl(DRM_IOCTL_MODE_GETCRTC, &crtc, "MODE_GETCRTC");
	printf("GETCRTC: fb %u mode %s valid %u\n", crtc.fb_id, crtc.mode.name,
	       crtc.mode_valid);

	/* Switch off (fb 0, no mode), then free everything. */
	memset(&crtc, 0, sizeof(crtc));
	crtc.crtc_id = crtc_ids[0];
	xioctl(DRM_IOCTL_MODE_SETCRTC, &crtc, "MODE_SETCRTC(off)");
	destroy_buf(&a);
	destroy_buf(&b);
	free(modes);
	close(fd);
	return 0;
}
