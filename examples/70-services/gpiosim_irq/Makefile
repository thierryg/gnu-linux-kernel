# SPDX-License-Identifier: GPL-2.0
obj-m += gpiosim_irq.o

KDIR ?= /opt/linux

all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) W=1 modules

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
