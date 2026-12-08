# SPDX-License-Identifier: GPL-2.0
obj-m += deferred_demo.o

KDIR ?= /opt/linux

all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) W=1 modules

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
