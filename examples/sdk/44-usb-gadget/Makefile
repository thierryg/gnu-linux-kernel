# SPDX-License-Identifier: GPL-2.0
# 44-usb-gadget: gadget function driver (usb_function) + FunctionFS daemon +
# host-side usbdevfs tool.
ifneq ($(KERNELRELEASE),)
obj-m += sdkgadget.o
else
KDIR ?= /opt/linux
USER_PROGS := user/sdkgadget_ffs user/sdkgadget_host

all: modules user
modules:
	$(MAKE) -C $(KDIR) M=$(CURDIR) W=1 modules
user: $(USER_PROGS)
user/sdkgadget_ffs: user/sdkgadget_ffs.c
	$(CC) -O2 -Wall -Wextra -o $@ $< -lpthread
user/sdkgadget_host: user/sdkgadget_host.c
	$(CC) -O2 -Wall -Wextra -o $@ $<
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
	rm -f $(USER_PROGS)
.PHONY: all modules user clean
endif
