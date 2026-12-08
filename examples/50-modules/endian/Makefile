# SPDX-License-Identifier: GPL-2.0
# With a Kbuild file present, Kbuild ignores this Makefile: it only
# serves "make" typed in this directory.
KDIR ?= /lib/modules/$(shell uname -r)/build
all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
