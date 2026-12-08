// SPDX-License-Identifier: BSD-3-Clause
/*
 * sdkgadget_ffs - a USB function implemented in user space with FunctionFS.
 *
 * The configfs function "ffs.NAME" is a placeholder; mounting
 * "mount -t functionfs NAME DIR" gives DIR/ep0. This daemon:
 *   1. writes the descriptors (FS + HS) and strings to ep0; f_fs then
 *      creates DIR/ep1 (bulk OUT) and DIR/ep2 (bulk IN), and the gadget can
 *      be bound to the UDC (binding fails until every ffs instance is ready)
 *   2. reads ep0 events in a thread: BIND, UNBIND, ENABLE (SET_CONFIGURATION),
 *      DISABLE, SETUP (control requests to its interface), SUSPEND, RESUME
 *   3. serves the data path: what the host writes on ep1 comes back reversed
 *      on ep2
 * Vendor request 0x01 (IN) returns "ffs-ok"; other requests are stalled.
 *
 *   sdkgadget_ffs DIR
 */
#include <endian.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/usb/functionfs.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define STR_INTERFACE "SDK FunctionFS function"

/* LE32() is not a constant expression: these are (static initializers) */
#if __BYTE_ORDER == __LITTLE_ENDIAN
#define LE16(x) ((__u16)(x))
#define LE32(x) ((__u32)(x))
#else
#define LE16(x) __builtin_bswap16(x)
#define LE32(x) __builtin_bswap32(x)
#endif

static const struct {
	struct usb_functionfs_descs_head_v2 header;
	__le32 fs_count;
	__le32 hs_count;
	struct {
		struct usb_interface_descriptor intf;
		struct usb_endpoint_descriptor_no_audio out, in;
	} __attribute__((packed)) fs, hs;
} __attribute__((packed)) descriptors = {
	.header = {
		.magic = LE32(FUNCTIONFS_DESCRIPTORS_MAGIC_V2),
		.length = LE32(sizeof(descriptors)),
		.flags = LE32(FUNCTIONFS_HAS_FS_DESC | FUNCTIONFS_HAS_HS_DESC),
	},
	.fs_count = LE32(3),
	.hs_count = LE32(3),
	.fs = {
		.intf = {
			.bLength = sizeof(descriptors.fs.intf),
			.bDescriptorType = USB_DT_INTERFACE,
			.bNumEndpoints = 2,
			.bInterfaceClass = USB_CLASS_VENDOR_SPEC,
			.iInterface = 1,	/* string 1 below */
		},
		.out = {
			.bLength = sizeof(descriptors.fs.out),
			.bDescriptorType = USB_DT_ENDPOINT,
			.bEndpointAddress = 1 | USB_DIR_OUT,	/* function-local */
			.bmAttributes = USB_ENDPOINT_XFER_BULK,
			.wMaxPacketSize = LE16(64),
		},
		.in = {
			.bLength = sizeof(descriptors.fs.in),
			.bDescriptorType = USB_DT_ENDPOINT,
			.bEndpointAddress = 2 | USB_DIR_IN,
			.bmAttributes = USB_ENDPOINT_XFER_BULK,
			.wMaxPacketSize = LE16(64),
		},
	},
	.hs = {
		.intf = {
			.bLength = sizeof(descriptors.hs.intf),
			.bDescriptorType = USB_DT_INTERFACE,
			.bNumEndpoints = 2,
			.bInterfaceClass = USB_CLASS_VENDOR_SPEC,
			.iInterface = 1,
		},
		.out = {
			.bLength = sizeof(descriptors.hs.out),
			.bDescriptorType = USB_DT_ENDPOINT,
			.bEndpointAddress = 1 | USB_DIR_OUT,
			.bmAttributes = USB_ENDPOINT_XFER_BULK,
			.wMaxPacketSize = LE16(512),
		},
		.in = {
			.bLength = sizeof(descriptors.hs.in),
			.bDescriptorType = USB_DT_ENDPOINT,
			.bEndpointAddress = 2 | USB_DIR_IN,
			.bmAttributes = USB_ENDPOINT_XFER_BULK,
			.wMaxPacketSize = LE16(512),
		},
	},
};

static const struct {
	struct usb_functionfs_strings_head header;
	struct {
		__le16 code;
		const char str1[sizeof(STR_INTERFACE)];
	} __attribute__((packed)) lang0;
} __attribute__((packed)) strings = {
	.header = {
		.magic = LE32(FUNCTIONFS_STRINGS_MAGIC),
		.length = LE32(sizeof(strings)),
		.str_count = LE32(1),
		.lang_count = LE32(1),
	},
	.lang0 = { LE16(0x0409), STR_INTERFACE },
};

static int ep0;

static const char *const event_names[] = {
	[FUNCTIONFS_BIND] = "BIND", [FUNCTIONFS_UNBIND] = "UNBIND",
	[FUNCTIONFS_ENABLE] = "ENABLE", [FUNCTIONFS_DISABLE] = "DISABLE",
	[FUNCTIONFS_SETUP] = "SETUP", [FUNCTIONFS_SUSPEND] = "SUSPEND",
	[FUNCTIONFS_RESUME] = "RESUME",
};

/* ep0: events from f_fs, and the data/status stage of control requests */
static void *ep0_thread(void *arg)
{
	struct usb_functionfs_event ev;

	(void)arg;
	for (;;) {
		ssize_t n = read(ep0, &ev, sizeof(ev));

		if (n < 0) {
			if (errno == EINTR)
				continue;
			perror("ffs: read ep0");
			return NULL;
		}
		if (ev.type > FUNCTIONFS_RESUME)
			continue;
		if (ev.type != FUNCTIONFS_SETUP) {
			printf("ffs: event %s\n", event_names[ev.type]);
			fflush(stdout);
			continue;
		}
		printf("ffs: SETUP bRequestType 0x%02x bRequest 0x%02x wLength %u\n",
		       ev.u.setup.bRequestType, ev.u.setup.bRequest,
		       le16toh(ev.u.setup.wLength));
		fflush(stdout);
		if ((ev.u.setup.bRequestType & USB_TYPE_MASK) == USB_TYPE_VENDOR &&
		    ev.u.setup.bRequestType & USB_DIR_IN && ev.u.setup.bRequest == 0x01) {
			size_t len = le16toh(ev.u.setup.wLength);

			if (write(ep0, "ffs-ok", len < 6 ? len : 6) < 0)
				perror("ffs: ep0 reply");
		} else if (ev.u.setup.bRequestType & USB_DIR_IN) {
			/* stall an IN request: a 0-byte read in the wrong direction */
			if (read(ep0, NULL, 0) < 0 && errno != EL2HLT)
				perror("ffs: stall");
		} else {
			if (write(ep0, NULL, 0) < 0 && errno != EL2HLT)
				perror("ffs: stall");
		}
	}
}

int main(int argc, char **argv)
{
	char path[256], buf[4096], out[4096];
	pthread_t th;
	int ep1, ep2;

	if (argc < 2) {
		fprintf(stderr, "usage: %s FFS_MOUNT_DIR\n", argv[0]);
		return 2;
	}
	setvbuf(stdout, NULL, _IOLBF, 0);
	snprintf(path, sizeof(path), "%s/ep0", argv[1]);
	ep0 = open(path, O_RDWR);
	if (ep0 < 0) {
		perror(path);
		return 1;
	}
	if (write(ep0, &descriptors, sizeof(descriptors)) < 0 ||
	    write(ep0, &strings, sizeof(strings)) < 0) {
		perror("ffs: write descriptors/strings");
		return 1;
	}
	printf("ffs: descriptors (%zu bytes) and strings written, ep1/ep2 created\n",
	       sizeof(descriptors));
	pthread_create(&th, NULL, ep0_thread, NULL);

	snprintf(path, sizeof(path), "%s/ep1", argv[1]);
	ep1 = open(path, O_RDWR);
	snprintf(path, sizeof(path), "%s/ep2", argv[1]);
	ep2 = open(path, O_RDWR);
	if (ep1 < 0 || ep2 < 0) {
		perror("ffs: open ep1/ep2");
		return 1;
	}
	for (;;) {
		/* blocks until the host configured the device and sent data */
		ssize_t n = read(ep1, buf, sizeof(buf));

		if (n < 0) {
			/* disconnected: wait for the next ENABLE */
			if (errno == ESHUTDOWN || errno == EINTR)
				continue;
			perror("ffs: read ep1");
			break;
		}
		for (ssize_t i = 0; i < n; i++)
			out[i] = buf[n - 1 - i];
		printf("ffs: ep1 got %zd bytes, sending them reversed on ep2\n", n);
		if (write(ep2, out, n) < 0 && errno != ESHUTDOWN)
			perror("ffs: write ep2");
	}
	return 0;
}
