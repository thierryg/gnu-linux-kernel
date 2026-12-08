# SPDX-License-Identifier: GPL-2.0
# Kbuild makefile: "make" here builds bootparm.ko against $(KDIR) (default /opt/linux).
obj-m += bootparm.o
KDIR ?= /opt/linux

all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) W=1 modules

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
