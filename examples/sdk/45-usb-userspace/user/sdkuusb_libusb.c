// SPDX-License-Identifier: BSD-3-Clause
/*
 * sdkuusb_libusb - the same user-space driver idea with libusb-1.0, the
 * portable library (Linux backend: the usbdevfs ioctls of sdkuusb_bot.c).
 *   sdkuusb_libusb VID:PID
 * Lists the devices, opens VID:PID, lets libusb detach the kernel driver
 * automatically while the interface is claimed, sends a SCSI INQUIRY
 * through Bulk-Only Transport, and releases the interface (the kernel
 * driver is reattached by libusb_release_interface()).
 */
#include <libusb-1.0/libusb.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
	/* CBW: "USBC", tag 7, 36 bytes IN, LUN 0, 6-byte INQUIRY for 36 bytes */
	uint8_t cbw[31] = { 0x55, 0x53, 0x42, 0x43, 7, 0, 0, 0, 36, 0, 0, 0,
			    0x80, 0, 6, 0x12, 0, 0, 0, 36, 0 };
	uint8_t data[64], csw[13];
	unsigned int vid, pid;
	libusb_device **list;
	libusb_device_handle *h;
	ssize_t n;
	int r, len;

	if (argc < 2 || sscanf(argv[1], "%x:%x", &vid, &pid) != 2) {
		fprintf(stderr, "usage: %s VID:PID\n", argv[0]);
		return 2;
	}
	if (libusb_init_context(NULL, NULL, 0)) {
		fprintf(stderr, "libusb_init_context failed\n");
		return 1;
	}
	n = libusb_get_device_list(NULL, &list);
	for (ssize_t i = 0; i < n; i++) {
		struct libusb_device_descriptor dd;

		libusb_get_device_descriptor(list[i], &dd);
		printf("bus %u device %u: %04x:%04x\n", libusb_get_bus_number(list[i]),
		       libusb_get_device_address(list[i]), dd.idVendor, dd.idProduct);
	}
	libusb_free_device_list(list, 1);

	h = libusb_open_device_with_vid_pid(NULL, vid, pid);
	if (!h) {
		fprintf(stderr, "cannot open %04x:%04x\n", vid, pid);
		return 1;
	}
	libusb_set_auto_detach_kernel_driver(h, 1);
	printf("kernel driver active on interface 0: %d\n",
	       libusb_kernel_driver_active(h, 0));
	r = libusb_claim_interface(h, 0);
	if (r) {
		fprintf(stderr, "claim: %s\n", libusb_strerror(r));
		return 1;
	}
	/* endpoint addresses of the f_mass_storage gadget: OUT 0x02, IN 0x81
	 * (a real tool reads them from libusb_get_active_config_descriptor) */
	r = libusb_bulk_transfer(h, 0x02, cbw, sizeof(cbw), &len, 2000);
	if (!r)
		r = libusb_bulk_transfer(h, 0x81, data, 36, &len, 2000);
	if (!r) {
		printf("INQUIRY: vendor \"%.8s\" product \"%.16s\"\n", data + 8,
		       data + 16);
		r = libusb_bulk_transfer(h, 0x81, csw, sizeof(csw), &len, 2000);
	}
	if (!r)
		printf("CSW: signature %.4s tag %u status %u\n", csw, csw[4], csw[12]);
	else
		printf("transfer: %s\n", libusb_strerror(r));
	libusb_release_interface(h, 0);	/* auto-detach: kernel driver back */
	libusb_close(h);
	libusb_exit(NULL);
	return r ? 1 : 0;
}
