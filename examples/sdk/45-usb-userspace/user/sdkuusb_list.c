// SPDX-License-Identifier: BSD-3-Clause
/*
 * sdkuusb_list - enumerate USB devices from user space, like a mini lsusb,
 * with usbdevfs only: walk /dev/bus/usb/BBB/DDD, read the cached raw
 * descriptors from the file, ask the speed (USBDEVFS_GET_SPEED) and the
 * string descriptors with a GET_DESCRIPTOR control transfer
 * (USBDEVFS_CONTROL). This is what libusb does under the hood on Linux.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/usb/ch9.h>
#include <linux/usbdevice_fs.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* GET_DESCRIPTOR(STRING, idx, en-US), UTF-16LE -> ASCII */
static void get_string(int fd, int idx, char *out, size_t len)
{
	unsigned char b[256];
	struct usbdevfs_ctrltransfer ct = {
		.bRequestType = USB_DIR_IN | USB_TYPE_STANDARD | USB_RECIP_DEVICE,
		.bRequest = USB_REQ_GET_DESCRIPTOR,
		.wValue = USB_DT_STRING << 8 | idx, .wIndex = 0x0409,
		.wLength = sizeof(b), .timeout = 1000, .data = b,
	};
	int n, i, j = 0;

	out[0] = 0;
	if (!idx)
		return;
	n = ioctl(fd, USBDEVFS_CONTROL, &ct);
	for (i = 2; i + 1 < n && j + 1 < (int)len; i += 2)
		out[j++] = b[i + 1] ? '?' : b[i];
	out[j] = 0;
}

/* walk the first configuration descriptor set: interfaces and endpoints */
static void print_config(const unsigned char *desc, ssize_t n)
{
	static const char *const tname[] = { "ctrl", "isoc", "bulk", "int" };
	ssize_t i;

	for (i = desc[0]; i + 2 <= n && desc[i]; i += desc[i]) {
		const unsigned char *d = desc + i;

		if (i > desc[0] && d[1] == USB_DT_CONFIG)
			break;
		if (d[1] == USB_DT_INTERFACE)
			printf("    interface %u alt %u: class %02x/%02x/%02x\n",
			       d[2], d[3], d[5], d[6], d[7]);
		else if (d[1] == USB_DT_ENDPOINT)
			printf("      endpoint 0x%02x %-4s maxpacket %u\n",
			       d[2], tname[d[3] & 3], d[4] | d[5] << 8);
	}
}

int main(void)
{
	static const char *const speeds[] = { "unknown", "low", "full", "high",
					      "wireless", "super", "super+" };
	struct dirent **buses, **devs;
	int nb, nd;

	nb = scandir("/dev/bus/usb", &buses, NULL, alphasort);
	for (int b = 0; b < nb; b++) {
		char dir[300];

		if (buses[b]->d_name[0] == '.')
			continue;
		snprintf(dir, sizeof(dir), "/dev/bus/usb/%s", buses[b]->d_name);
		nd = scandir(dir, &devs, NULL, alphasort);
		for (int d = 0; d < nd; d++) {
			unsigned char desc[4096];
			char path[600], man[128], prod[128];
			struct usb_device_descriptor *dd = (void *)desc;
			int fd, sp;
			ssize_t n;

			if (devs[d]->d_name[0] == '.')
				continue;
			snprintf(path, sizeof(path), "%s/%s", dir, devs[d]->d_name);
			fd = open(path, O_RDWR);
			if (fd < 0)
				continue;
			n = read(fd, desc, sizeof(desc));
			if (n < (ssize_t)sizeof(*dd)) {
				close(fd);
				continue;
			}
			sp = ioctl(fd, USBDEVFS_GET_SPEED);
			get_string(fd, dd->iManufacturer, man, sizeof(man));
			get_string(fd, dd->iProduct, prod, sizeof(prod));
			printf("%s: %04x:%04x USB %x.%02x, %s speed, \"%s\" \"%s\"\n",
			       path, dd->idVendor, dd->idProduct,
			       dd->bcdUSB >> 8, dd->bcdUSB & 0xff,
			       sp >= 0 && sp < 7 ? speeds[sp] : "?", man, prod);
			print_config(desc, n);
			close(fd);
		}
	}
	return 0;
}
