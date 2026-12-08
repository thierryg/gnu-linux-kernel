# SPDX-License-Identifier: GPL-2.0
# Standalone (out-of-tree) module Makefile. With M= set, Kbuild reads this
# file a second time from the kernel tree; only obj-m matters then.
obj-m += hello.o

KDIR ?= /lib/modules/$(shell uname -r)/build

all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
