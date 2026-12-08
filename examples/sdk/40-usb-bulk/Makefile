# SPDX-License-Identifier: GPL-2.0
# 40-usb-bulk: generic USB driver (bulk URBs, anchors, autosuspend) + tests.
ifneq ($(KERNELRELEASE),)
obj-m += sdkbulk.o
else
KDIR ?= /opt/linux
USER_PROGS := user/sdkbulk_loop user/testusb

all: modules user
modules:
	$(MAKE) -C $(KDIR) M=$(CURDIR) W=1 modules
user: $(USER_PROGS)
user/sdkbulk_loop: user/sdkbulk_loop.c
	$(CC) -O2 -Wall -Wextra -o $@ $<
# testusb: the kernel's own usbtest client (tools/usb/testusb.c), for comparison
user/testusb: $(KDIR)/tools/usb/testusb.c
	$(CC) -O2 -Wall -o $@ $< -lpthread
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
	rm -f $(USER_PROGS)
.PHONY: all modules user clean
endif
