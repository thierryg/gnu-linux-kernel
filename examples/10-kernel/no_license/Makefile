# SPDX-License-Identifier: GPL-2.0
# Kbuild makefile: "make" here builds no_license.ko against $(KDIR) (default /opt/linux).
obj-m += no_license.o

KDIR ?= /opt/linux

all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) W=1 modules

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
