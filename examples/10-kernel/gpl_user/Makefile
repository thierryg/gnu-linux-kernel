# SPDX-License-Identifier: GPL-2.0
# Kbuild makefile: "make" here builds gpl_user.ko against $(KDIR) (default /opt/linux).
obj-m += gpl_user.o
ccflags-y += -I$(src)/../prop_lib
# prop_lib_answer() is exported by ../prop_lib: tell modpost where its CRC is
KBUILD_EXTRA_SYMBOLS := $(src)/../prop_lib/Module.symvers
KDIR ?= /opt/linux

all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) W=1 modules

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
