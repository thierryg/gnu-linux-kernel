# SPDX-License-Identifier: GPL-2.0
# 41-usb-hid: HID driver (hid_driver) + uhid emulator, evtest and hidraw tools.
ifneq ($(KERNELRELEASE),)
obj-m += sdkhid.o
else
KDIR ?= /opt/linux
USER_PROGS := user/sdkhid_uhid user/sdkhid_events user/sdkhid_hidraw

all: modules user
modules:
	$(MAKE) -C $(KDIR) M=$(CURDIR) W=1 modules
user: $(USER_PROGS)
user/%: user/%.c user/sdkhid_desc.h
	$(CC) -O2 -Wall -Wextra -o $@ $<
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
	rm -f $(USER_PROGS)
.PHONY: all modules user clean
endif
