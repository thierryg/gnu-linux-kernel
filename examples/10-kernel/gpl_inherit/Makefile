# SPDX-License-Identifier: GPL-2.0
# Kbuild makefile: "make" here builds gpl_inherit.ko against $(KDIR) (default /opt/linux).
obj-m += gpl_inherit.o
ccflags-y += -I$(src)/../prop_lib
KBUILD_EXTRA_SYMBOLS := $(src)/../prop_lib/Module.symvers
KDIR ?= /opt/linux

all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) W=1 modules

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
