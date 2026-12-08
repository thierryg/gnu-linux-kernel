# SPDX-License-Identifier: GPL-2.0
# 45-usb-userspace: user-space USB drivers (usbdevfs) against a mass-storage
# gadget; no kernel module (usb-storage and the gadget are in-tree).
ifneq ($(KERNELRELEASE),)
obj-m :=
else
KDIR ?= /opt/linux
USER_PROGS := user/sdkuusb_list user/sdkuusb_bot
# the libusb version only if libusb-1.0-0-dev is installed
ifneq ($(wildcard /usr/include/libusb-1.0/libusb.h),)
USER_PROGS += user/sdkuusb_libusb
endif

all: modules user
modules:
user: $(USER_PROGS)
user/sdkuusb_libusb: user/sdkuusb_libusb.c
	$(CC) -O2 -Wall -Wextra -o $@ $< -lusb-1.0
user/%: user/%.c
	$(CC) -O2 -Wall -Wextra -o $@ $<
clean:
	rm -f $(USER_PROGS) user/sdkuusb_libusb
.PHONY: all modules user clean
endif
