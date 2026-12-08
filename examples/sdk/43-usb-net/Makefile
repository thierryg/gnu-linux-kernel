# SPDX-License-Identifier: GPL-2.0
# 43-usb-net: USB network driver (CDC ECM host side on raw usbcore + netdev).
ifneq ($(KERNELRELEASE),)
obj-m += sdknet.o
else
KDIR ?= /opt/linux
USER_PROGS :=

all: modules user
modules:
	$(MAKE) -C $(KDIR) M=$(CURDIR) W=1 modules
user: $(USER_PROGS)
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
.PHONY: all modules user clean
endif
