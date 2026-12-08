// SPDX-License-Identifier: BSD-3-Clause
/*
 * vidtest.c - capture frames from a V4L2 device with the raw ioctls
 * (what v4l2-ctl --stream-mmap does), no libv4l needed.
 *
 *   vidtest /dev/videoN FRAMES
 *
 * QUERYCAP, ENUM_FMT, ENUM_FRAMESIZES, S_FMT (640x480 YUYV), QUERYCTRL,
 * REQBUFS (4 x MMAP), QUERYBUF + mmap, QBUF, STREAMON, then DQBUF/QBUF in a
 * poll() loop. Halfway through, S_CTRL raises the brightness. For each
 * frame: sequence, size, interval, luma of the first pixel and a checksum.
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define NBUF 4

static int fd;

static void xioctl(unsigned long req, void *arg, const char *name)
{
	int r;

	do
		r = ioctl(fd, req, arg);
	while (r < 0 && errno == EINTR);
	if (r < 0) {
		perror(name);
		exit(1);
	}
}

static void fourcc(uint32_t f, char *s)
{
	s[0] = f & 0xff;
	s[1] = (f >> 8) & 0xff;
	s[2] = (f >> 16) & 0xff;
	s[3] = f >> 24;
	s[4] = 0;
}

int main(int argc, char **argv)
{
	struct v4l2_capability cap;
	struct v4l2_fmtdesc fd_desc;
	struct v4l2_frmsizeenum fs;
	struct v4l2_format fmt;
	struct v4l2_queryctrl qc;
	struct v4l2_requestbuffers rb;
	struct v4l2_buffer b;
	struct v4l2_control ctl;
	void *mem[NBUF];
	size_t len[NBUF];
	enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
	uint64_t last_ts = 0;
	int i, n, frames;
	char fcc[5];

	if (argc != 3) {
		fprintf(stderr, "usage: %s /dev/videoN FRAMES\n", argv[0]);
		return 2;
	}
	frames = atoi(argv[2]);
	fd = open(argv[1], O_RDWR);
	if (fd < 0) {
		perror(argv[1]);
		return 1;
	}

	xioctl(VIDIOC_QUERYCAP, &cap, "VIDIOC_QUERYCAP");
	printf("driver %s card \"%s\" bus %s caps 0x%08x device_caps 0x%08x\n",
	       cap.driver, cap.card, cap.bus_info, cap.capabilities,
	       cap.device_caps);

	memset(&fd_desc, 0, sizeof(fd_desc));
	fd_desc.type = type;
	while (ioctl(fd, VIDIOC_ENUM_FMT, &fd_desc) == 0) {
		fourcc(fd_desc.pixelformat, fcc);
		printf("format %u: %s \"%s\" sizes:", fd_desc.index, fcc,
		       fd_desc.description);
		memset(&fs, 0, sizeof(fs));
		fs.pixel_format = fd_desc.pixelformat;
		while (ioctl(fd, VIDIOC_ENUM_FRAMESIZES, &fs) == 0) {
			printf(" %ux%u", fs.discrete.width, fs.discrete.height);
			fs.index++;
		}
		printf("\n");
		fd_desc.index++;
	}

	memset(&fmt, 0, sizeof(fmt));
	fmt.type = type;
	fmt.fmt.pix.width = 600;	/* not supported: driver picks nearest */
	fmt.fmt.pix.height = 400;
	fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_YUYV;
	xioctl(VIDIOC_S_FMT, &fmt, "VIDIOC_S_FMT");
	fourcc(fmt.fmt.pix.pixelformat, fcc);
	printf("S_FMT 600x400 -> %ux%u %s bytesperline %u sizeimage %u\n",
	       fmt.fmt.pix.width, fmt.fmt.pix.height, fcc,
	       fmt.fmt.pix.bytesperline, fmt.fmt.pix.sizeimage);

	memset(&qc, 0, sizeof(qc));
	qc.id = V4L2_CID_BRIGHTNESS;
	xioctl(VIDIOC_QUERYCTRL, &qc, "VIDIOC_QUERYCTRL");
	printf("control \"%s\" min %d max %d default %d\n", qc.name,
	       qc.minimum, qc.maximum, qc.default_value);

	memset(&rb, 0, sizeof(rb));
	rb.count = NBUF;
	rb.type = type;
	rb.memory = V4L2_MEMORY_MMAP;
	xioctl(VIDIOC_REQBUFS, &rb, "VIDIOC_REQBUFS");
	printf("REQBUFS: %u buffers\n", rb.count);

	for (i = 0; i < NBUF; i++) {
		memset(&b, 0, sizeof(b));
		b.type = type;
		b.memory = V4L2_MEMORY_MMAP;
		b.index = i;
		xioctl(VIDIOC_QUERYBUF, &b, "VIDIOC_QUERYBUF");
		len[i] = b.length;
		mem[i] = mmap(NULL, b.length, PROT_READ, MAP_SHARED, fd,
			      b.m.offset);
		if (mem[i] == MAP_FAILED) {
			perror("mmap");
			return 1;
		}
		xioctl(VIDIOC_QBUF, &b, "VIDIOC_QBUF");
	}
	xioctl(VIDIOC_STREAMON, &type, "VIDIOC_STREAMON");

	for (n = 0; n < frames; n++) {
		struct pollfd p = { .fd = fd, .events = POLLIN };
		const uint8_t *px;
		uint32_t sum = 0;
		uint64_t ts;
		unsigned int k;

		if (poll(&p, 1, 2000) <= 0) {
			fprintf(stderr, "poll timeout\n");
			return 1;
		}
		memset(&b, 0, sizeof(b));
		b.type = type;
		b.memory = V4L2_MEMORY_MMAP;
		xioctl(VIDIOC_DQBUF, &b, "VIDIOC_DQBUF");
		px = mem[b.index];
		for (k = 0; k < b.bytesused; k++)
			sum = sum * 31 + px[k];
		ts = b.timestamp.tv_sec * 1000000ULL + b.timestamp.tv_usec;
		printf("frame seq %2u buf %u bytes %u dt %4llu ms Y0 %3u sum %08x\n",
		       b.sequence, b.index, b.bytesused,
		       last_ts ? (unsigned long long)(ts - last_ts + 500) / 1000
			       : 0ULL, px[0], sum);
		last_ts = ts;
		xioctl(VIDIOC_QBUF, &b, "VIDIOC_QBUF");

		if (n == frames / 2) {
			ctl.id = V4L2_CID_BRIGHTNESS;
			ctl.value = 200;
			xioctl(VIDIOC_S_CTRL, &ctl, "VIDIOC_S_CTRL");
			printf("S_CTRL brightness = 200\n");
		}
	}

	xioctl(VIDIOC_STREAMOFF, &type, "VIDIOC_STREAMOFF");
	for (i = 0; i < NBUF; i++)
		munmap(mem[i], len[i]);
	rb.count = 0;
	xioctl(VIDIOC_REQBUFS, &rb, "VIDIOC_REQBUFS(0)");
	close(fd);
	return 0;
}
