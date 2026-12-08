// SPDX-License-Identifier: BSD-3-Clause
/*
 * sdkgadget_host - host-side test tool talking to a USB device through
 * usbdevfs (/dev/bus/usb/BBB/DDD): no kernel driver needed.
 *
 *   sdkgadget_host VID:PID CMD [ARGS]... [CMD [ARGS]...]...
 *     info             interfaces and endpoints of the active configuration
 *     claim IF         claim interface IF (the following commands use it)
 *     vout REQ VALUE   vendor OUT control request to the interface, no data
 *     vin REQ LEN      vendor IN control request, prints the bytes
 *     write STRING     bulk OUT transfer on the claimed interface
 *     writex N         bulk OUT transfer of N 'x' bytes
 *     read LEN         bulk IN transfer, printed as text
 *     status           interrupt IN transfer (8 bytes: le32 seq, le32 count)
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/usb/ch9.h>
#include <linux/usbdevice_fs.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

struct ep { unsigned char addr, type; unsigned short maxp; };
struct intf { int num, nep; struct ep ep[8]; };

static struct intf intfs[8];
static int nintf;

#define VENDOR_INTF	(USB_TYPE_VENDOR | USB_RECIP_INTERFACE)

static unsigned int le32(const unsigned char *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (unsigned int)p[3] << 24;
}

static void print_ep(const struct ep *e)
{
	static const char *const tname[] = { "ctrl", "isoc", "bulk", "int" };

	printf(" ep 0x%02x %s %s/%u", e->addr, e->addr & USB_DIR_IN ? "in" : "out",
	       tname[e->type], e->maxp);
}

/* find /dev/bus/usb/BBB/DDD of VID:PID through sysfs */
static int open_dev(unsigned int vid, unsigned int pid)
{
	char path[256], buf[16];
	unsigned int v, p, bus, dev;

	for (int i = 1; i < 16; i++) {
		for (int port = 1; port < 16; port++) {
			FILE *f;

			snprintf(path, sizeof(path),
				 "/sys/bus/usb/devices/%d-%d/idVendor", i, port);
			f = fopen(path, "r");
			if (!f)
				continue;
			v = fgets(buf, sizeof(buf), f) ? strtoul(buf, NULL, 16) : 0;
			fclose(f);
			snprintf(path, sizeof(path),
				 "/sys/bus/usb/devices/%d-%d/idProduct", i, port);
			f = fopen(path, "r");
			p = f && fgets(buf, sizeof(buf), f) ? strtoul(buf, NULL, 16) : 0;
			if (f)
				fclose(f);
			if (v != vid || p != pid)
				continue;
			snprintf(path, sizeof(path), "/sys/bus/usb/devices/%d-%d/devnum",
				 i, port);
			f = fopen(path, "r");
			dev = f && fgets(buf, sizeof(buf), f) ? atoi(buf) : 0;
			if (f)
				fclose(f);
			bus = i;
			snprintf(path, sizeof(path), "/dev/bus/usb/%03u/%03u", bus, dev);
			printf("device %04x:%04x is %s\n", vid, pid, path);
			return open(path, O_RDWR);
		}
	}
	errno = ENODEV;
	return -1;
}

/* reading the usbdevfs file returns the cached raw descriptors */
static void parse_descriptors(int fd)
{
	unsigned char d[4096];
	ssize_t n = read(fd, d, sizeof(d));
	struct intf *cur = NULL;

	for (ssize_t i = 0; i + 2 <= n && d[i]; i += d[i]) {
		if (d[i + 1] == USB_DT_INTERFACE && d[i + 3] == 0 && nintf < 8) {
			cur = &intfs[nintf++];		/* altsetting 0 only */
			cur->num = d[i + 2];
			cur->nep = 0;
		} else if (d[i + 1] == USB_DT_INTERFACE) {
			cur = NULL;
		} else if (d[i + 1] == USB_DT_ENDPOINT && cur && cur->nep < 8) {
			struct ep *e = &cur->ep[cur->nep++];

			e->addr = d[i + 2];
			e->type = d[i + 3] & 3;
			e->maxp = d[i + 4] | d[i + 5] << 8;
		} else if (d[i + 1] == USB_DT_CONFIG && nintf) {
			break;				/* first configuration only */
		}
	}
}

static int find_ep(int ifnum, int type, int in)
{
	for (int i = 0; i < nintf; i++)
		if (intfs[i].num == ifnum)
			for (int j = 0; j < intfs[i].nep; j++)
				if (intfs[i].ep[j].type == type &&
				    !!(intfs[i].ep[j].addr & USB_DIR_IN) == in)
					return intfs[i].ep[j].addr;
	return -1;
}

static int xfer(int fd, int ep, void *buf, unsigned int len)
{
	struct usbdevfs_bulktransfer bt = {
		.ep = ep, .len = len, .timeout = 1000, .data = buf,
	};

	/* USBDEVFS_BULK also handles interrupt endpoints */
	return ioctl(fd, USBDEVFS_BULK, &bt);
}

int main(int argc, char **argv)
{
	unsigned int vid, pid;
	unsigned char buf[4096];
	int fd, ifnum = 0, r;

	if (argc < 3 || sscanf(argv[1], "%x:%x", &vid, &pid) != 2) {
		fprintf(stderr, "usage: %s VID:PID CMD...\n", argv[0]);
		return 2;
	}
	fd = open_dev(vid, pid);
	if (fd < 0) {
		perror("open device");
		return 1;
	}
	parse_descriptors(fd);
	for (int a = 2; a < argc; a++) {
		const char *c = argv[a];

		if (!strcmp(c, "info")) {
			for (int i = 0; i < nintf; i++) {
				printf("interface %d:", intfs[i].num);
				for (int j = 0; j < intfs[i].nep; j++)
					print_ep(&intfs[i].ep[j]);
				printf("\n");
			}
		} else if (!strcmp(c, "claim") && a + 1 < argc) {
			ifnum = atoi(argv[++a]);
			r = ioctl(fd, USBDEVFS_CLAIMINTERFACE, &ifnum);
			printf("claim interface %d: %s\n", ifnum,
			       r ? strerror(errno) : "ok");
			if (r)
				return 1;
		} else if (!strcmp(c, "vout") && a + 2 < argc) {
			struct usbdevfs_ctrltransfer ct = {
				.bRequestType = USB_DIR_OUT | VENDOR_INTF,
				.bRequest = strtoul(argv[a + 1], NULL, 0),
				.wValue = strtoul(argv[a + 2], NULL, 0),
				.wIndex = ifnum, .wLength = 0,
				.timeout = 1000, .data = NULL,
			};

			a += 2;
			r = ioctl(fd, USBDEVFS_CONTROL, &ct);
			printf("vendor OUT req 0x%02x value %u: %s\n", ct.bRequest,
			       ct.wValue,
			       r < 0 ? strerror(errno) : "ok");
		} else if (!strcmp(c, "vin") && a + 2 < argc) {
			struct usbdevfs_ctrltransfer ct = {
				.bRequestType = USB_DIR_IN | VENDOR_INTF,
				.bRequest = strtoul(argv[a + 1], NULL, 0), .wValue = 0,
				.wIndex = ifnum, .wLength = atoi(argv[a + 2]),
				.timeout = 1000, .data = buf,
			};

			a += 2;
			r = ioctl(fd, USBDEVFS_CONTROL, &ct);
			if (r < 0) {
				printf("vendor IN req 0x%02x: %s\n", ct.bRequest,
				       strerror(errno));
				continue;
			}
			printf("vendor IN req 0x%02x: %d bytes:", ct.bRequest, r);
			for (int i = 0; i < r; i++)
				printf(" %02x", buf[i]);
			printf("\n");
		} else if (!strcmp(c, "write") && a + 1 < argc) {
			int ep = find_ep(ifnum, USB_ENDPOINT_XFER_BULK, 0);

			c = argv[++a];
			r = xfer(fd, ep, (void *)c, strlen(c));
			printf("bulk OUT ep 0x%02x: %d bytes \"%s\"%s%s\n", ep, r, c,
			       r < 0 ? " " : "", r < 0 ? strerror(errno) : "");
		} else if (!strcmp(c, "writex") && a + 1 < argc) {
			int ep = find_ep(ifnum, USB_ENDPOINT_XFER_BULK, 0);
			int n = atoi(argv[++a]);

			if (n < 0 || n > (int)sizeof(buf))
				n = sizeof(buf);
			memset(buf, 'x', n);
			r = xfer(fd, ep, buf, n);
			printf("bulk OUT ep 0x%02x: %d bytes of 'x'%s%s\n", ep, r,
			       r < 0 ? " " : "", r < 0 ? strerror(errno) : "");
		} else if (!strcmp(c, "read") && a + 1 < argc) {
			int ep = find_ep(ifnum, USB_ENDPOINT_XFER_BULK, 1);

			r = xfer(fd, ep, buf, atoi(argv[++a]));
			if (r < 0)
				printf("bulk IN ep 0x%02x: %s\n", ep, strerror(errno));
			else if (r > 40)	/* long: show the start and the end */
				printf("bulk IN ep 0x%02x: %d bytes \"%.8s...%.8s\"\n",
				       ep, r,
				       buf, buf + r - 8);
			else
				printf("bulk IN ep 0x%02x: %d bytes \"%.*s\"\n", ep, r, r,
				       buf);
		} else if (!strcmp(c, "status")) {
			int ep = find_ep(ifnum, USB_ENDPOINT_XFER_INT, 1);

			r = xfer(fd, ep, buf, 8);
			if (r == 8)
				printf("interrupt IN ep 0x%02x: seq %u, %u bytes %s\n",
				       ep, le32(buf), le32(buf + 4), "processed");
			else
				printf("interrupt IN ep 0x%02x: %d %s\n", ep, r,
				       r < 0 ? strerror(errno) : "");
		} else {
			fprintf(stderr, "bad command %s\n", c);
			return 2;
		}
	}
	close(fd);	/* releases the claimed interface */
	return 0;
}
