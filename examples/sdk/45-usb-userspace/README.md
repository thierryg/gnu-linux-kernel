<!-- SPDX-License-Identifier: BSD-3-Clause -->
# 45-usb-userspace: user-space USB drivers (usbdevfs) and mass storage

No kernel module here: the device is the configfs `mass_storage` gadget
function (1209:0007) backed by a file, the host side first goes through the
kernel path (usb-storage -> SCSI -> sd -> `/dev/sdX`), then through two
user-space programs that only use usbdevfs ioctls:
`user/sdkuusb_list.c` (enumeration, string descriptors, speed: a mini
lsusb) and `user/sdkuusb_bot.c` (a Bulk-Only Transport driver: detach
usb-storage with `USBDEVFS_DISCONNECT_CLAIM`, CBW/data/CSW with sync and
async URBs, `USBDEVFS_CONNECT` to give the interface back).

Real hardware: the same code drives any BOT disk (replace 1209:0007).
libusb-1.0 wraps exactly these ioctls (`libusb_detach_kernel_driver`,
`libusb_bulk_transfer`, `libusb_submit_transfer`); prefer it for portable
tools. The generator new-driver.sh does not apply (no kernel module).
