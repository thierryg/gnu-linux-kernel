# SPDX-License-Identifier: GPL-2.0
obj-m += kdt_noimport.o
# Symbols exported by another out-of-tree module: point modpost at its
# Module.symvers, otherwise it warns "kdt_hello undefined!" and the module
# gets no CRC for it.
KBUILD_EXTRA_SYMBOLS := $(CURDIR)/../provider/Module.symvers
KDIR ?= /lib/modules/$(shell uname -r)/build
all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) KBUILD_EXTRA_SYMBOLS=$(KBUILD_EXTRA_SYMBOLS) modules
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
