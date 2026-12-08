// SPDX-License-Identifier: BSD-3-Clause
/*
 * sdkuusb_bot - a user-space USB driver: talks the USB Mass Storage
 * Bulk-Only Transport (BOT) protocol to a disk with usbdevfs ioctls only,
 * after detaching the kernel driver (usb-storage) from the interface, then
 * gives the interface back to the kernel.
 *
 *   sdkuusb_bot VID:PID
 *
 * BOT in one paragraph: every SCSI command is a 31-byte Command Block
 * Wrapper (CBW, signature "USBC") sent on the bulk OUT endpoint, followed
 * by an optional data stage on bulk IN or OUT, and a 13-byte Command Status
 * Wrapper (CSW, signature "USBS") read from bulk IN, whose tag must match
 * the CBW's and whose bCSWStatus is 0 (passed), 1 (failed: ask REQUEST
 * SENSE) or 2 (phase error: reset recovery).
 *
 * usbdevfs calls used: USBDEVFS_GET_CAPABILITIES, USBDEVFS_GETDRIVER,
 * USBDEVFS_DISCONNECT_CLAIM (detach the kernel driver + claim, atomically),
 * USBDEVFS_BULK (synchronous), USBDEVFS_SUBMITURB + USBDEVFS_REAPURB
 * (asynchronous: here for the READ(10) data stage), USBDEVFS_RELEASEINTERFACE
 * and USBDEVFS_IOCTL(USBDEVFS_CONNECT) to rebind the kernel driver.
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/usb/ch9.h>
#include <linux/usbdevice_fs.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

struct cbw {
	uint32_t sig;		/* 0x43425355 "USBC" */
	uint32_t tag;
	uint32_t data_len;
	uint8_t flags;		/* bit 7: data IN */
	uint8_t lun;
	uint8_t cb_len;
	uint8_t cb[16];
} __attribute__((packed));

struct csw {
	uint32_t sig;		/* 0x53425355 "USBS" */
	uint32_t tag;
	uint32_t residue;
	uint8_t status;
} __attribute__((packed));

static int fd, ep_in, ep_out, ifnum;
static uint32_t tag = 1;

static int open_dev(const char *id, char *path, size_t plen)
{
	char cmd[128];
	unsigned int bus, dev;
	FILE *p;

	/* lsusb -d VID:PID prints "Bus 001 Device 002: ID ..." */
	snprintf(cmd, sizeof(cmd), "lsusb -d %s", id);
	p = popen(cmd, "r");
	if (!p || fscanf(p, "Bus %u Device %u", &bus, &dev) != 2) {
		fprintf(stderr, "device %s not found\n", id);
		return -1;
	}
	pclose(p);
	snprintf(path, plen, "/dev/bus/usb/%03u/%03u", bus, dev);
	return open(path, O_RDWR);
}

static int bulk(int ep, void *buf, unsigned int len)
{
	struct usbdevfs_bulktransfer bt = {
		.ep = ep, .len = len, .timeout = 2000, .data = buf,
	};

	return ioctl(fd, USBDEVFS_BULK, &bt);
}

/* data IN stage with an asynchronous URB: submit, then reap (blocking) */
static int async_in(void *buf, unsigned int len)
{
	struct usbdevfs_urb urb, *done = NULL;

	memset(&urb, 0, sizeof(urb));
	urb.type = USBDEVFS_URB_TYPE_BULK;
	urb.endpoint = ep_in;
	urb.buffer = buf;
	urb.buffer_length = len;
	urb.usercontext = (void *)0x5d4;
	if (ioctl(fd, USBDEVFS_SUBMITURB, &urb) < 0)
		return -1;
	/* a real program would poll() the fd (POLLOUT = URB completed) and
	 * keep several URBs in flight */
	if (ioctl(fd, USBDEVFS_REAPURB, &done) < 0)
		return -1;
	if (done != &urb || done->status) {
		errno = done ? -done->status : EIO;
		return -1;
	}
	printf("  async URB reaped: context %p, status %d, %d bytes\n",
	       done->usercontext, done->status, done->actual_length);
	return done->actual_length;
}

/* one SCSI command through BOT */
static int scsi(const uint8_t *cb, int cb_len, void *data, unsigned int len, int async)
{
	struct cbw c = { .sig = 0x43425355, .tag = tag++, .data_len = len,
			 .flags = len ? 0x80 : 0, .lun = 0, .cb_len = cb_len };
	struct csw s;
	int n = 0;

	memcpy(c.cb, cb, cb_len);
	if (bulk(ep_out, &c, sizeof(c)) != sizeof(c)) {
		perror("CBW");
		return -1;
	}
	if (len) {
		n = async ? async_in(data, len) : bulk(ep_in, data, len);
		if (n < 0) {
			perror("data stage");
			return -1;
		}
	}
	if (bulk(ep_in, &s, sizeof(s)) != sizeof(s) || s.sig != 0x53425355 ||
	    s.tag != c.tag) {
		fprintf(stderr, "bad CSW\n");
		return -1;
	}
	printf("  CBW tag %u op 0x%02x -> %d data bytes, CSW status %u residue %u\n",
	       c.tag, cb[0], n, s.status, s.residue);
	return s.status ? -1 : n;
}

static void find_endpoints(void)
{
	unsigned char d[1024];
	ssize_t n;

	lseek(fd, 0, SEEK_SET);
	n = read(fd, d, sizeof(d));
	for (ssize_t i = 0; i + 2 <= n && d[i]; i += d[i]) {
		if (d[i + 1] == USB_DT_INTERFACE && d[i + 5] == USB_CLASS_MASS_STORAGE)
			ifnum = d[i + 2];
		if (d[i + 1] == USB_DT_ENDPOINT &&
		    (d[i + 3] & 3) == USB_ENDPOINT_XFER_BULK) {
			if (d[i + 2] & USB_DIR_IN)
				ep_in = d[i + 2];
			else
				ep_out = d[i + 2];
		}
	}
}

int main(int argc, char **argv)
{
	static const uint8_t tur[6] = { 0x00 };			/* TEST UNIT READY */
	static const uint8_t inquiry[6] = { 0x12, 0, 0, 0, 36, 0 };
	static const uint8_t capacity[10] = { 0x25 };		/* READ CAPACITY(10) */
	/* READ(10), LBA 0, 1 block */
	uint8_t read10[10] = { 0x28, 0, 0, 0, 0, 0, 0, 0, 1, 0 };
	struct usbdevfs_disconnect_claim dc;
	struct usbdevfs_getdriver gd;
	struct usbdevfs_ioctl ioc;
	uint8_t buf[4096];
	char path[64];
	uint32_t caps = 0, lba, bs;

	if (argc < 2) {
		fprintf(stderr, "usage: %s VID:PID\n", argv[0]);
		return 2;
	}
	setvbuf(stdout, NULL, _IOLBF, 0);
	fd = open_dev(argv[1], path, sizeof(path));
	if (fd < 0)
		return 1;
	find_endpoints();
	ioctl(fd, USBDEVFS_GET_CAPABILITIES, &caps);
	printf("%s: interface %d, bulk IN 0x%02x OUT 0x%02x, capabilities 0x%x\n",
	       path, ifnum, ep_in, ep_out, caps);

	memset(&gd, 0, sizeof(gd));
	gd.interface = ifnum;
	if (!ioctl(fd, USBDEVFS_GETDRIVER, &gd))
		printf("kernel driver on interface %d: %s -> detaching it\n", ifnum,
		       gd.driver);
	/* detach whatever kernel driver is bound and claim, in one step */
	memset(&dc, 0, sizeof(dc));
	dc.interface = ifnum;
	if (ioctl(fd, USBDEVFS_DISCONNECT_CLAIM, &dc)) {
		perror("USBDEVFS_DISCONNECT_CLAIM");
		return 1;
	}
	printf("interface %d claimed by user space\n", ifnum);

	printf("TEST UNIT READY:\n");
	scsi(tur, 6, NULL, 0, 0);
	printf("INQUIRY:\n");
	if (scsi(inquiry, 6, buf, 36, 0) >= 36)
		printf("  vendor \"%.8s\" product \"%.16s\" revision \"%.4s\"\n",
		       buf + 8, buf + 16, buf + 32);
	printf("READ CAPACITY(10):\n");
	if (scsi(capacity, 10, buf, 8, 0) == 8) {
		lba = (uint32_t)buf[0] << 24 | buf[1] << 16 | buf[2] << 8 | buf[3];
		bs = (uint32_t)buf[4] << 24 | buf[5] << 16 | buf[6] << 8 | buf[7];
		printf("  last LBA %u, block size %u: %u KiB\n", lba, bs,
		       (unsigned int)(((uint64_t)lba + 1) * bs / 1024));
	}
	printf("READ(10) LBA 0, 1 block (asynchronous URB):\n");
	if (scsi(read10, 10, buf, 512, 1) == 512)
		printf("  bytes 0-15: %.16s  signature at 510: %02x %02x\n", buf,
		       buf[510], buf[511]);

	/* give the interface back to usb-storage */
	ioctl(fd, USBDEVFS_RELEASEINTERFACE, &ifnum);
	memset(&ioc, 0, sizeof(ioc));
	ioc.ifno = ifnum;
	ioc.ioctl_code = USBDEVFS_CONNECT;
	if (ioctl(fd, USBDEVFS_IOCTL, &ioc) < 0)
		perror("USBDEVFS_CONNECT");
	else
		printf("interface %d released, kernel driver reattached\n", ifnum);
	close(fd);
	return 0;
}
