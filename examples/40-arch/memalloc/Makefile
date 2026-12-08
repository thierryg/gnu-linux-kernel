# SPDX-License-Identifier: GPL-2.0
# Out-of-tree module: make KDIR=/opt/linux (W=1 = extra warnings)
obj-m += memalloc.o
KDIR ?= /opt/linux

all:
	$(MAKE) -C $(KDIR) M=$(PWD) W=1 modules

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean
