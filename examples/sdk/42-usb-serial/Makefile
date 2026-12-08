# SPDX-License-Identifier: GPL-2.0
# 42-usb-serial: USB serial driver (usb_serial_driver) + termios test.
ifneq ($(KERNELRELEASE),)
obj-m += sdkserial.o
else
KDIR ?= /opt/linux
USER_PROGS := user/sdkserial_xfer

all: modules user
modules:
	$(MAKE) -C $(KDIR) M=$(CURDIR) W=1 modules
user: $(USER_PROGS)
user/%: user/%.c
	$(CC) -O2 -Wall -Wextra -o $@ $<
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
	rm -f $(USER_PROGS)
.PHONY: all modules user clean
endif
