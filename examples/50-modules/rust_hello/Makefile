# SPDX-License-Identifier: GPL-2.0
# Out-of-tree Rust module: same Kbuild line as for C; the kernel must have
# been built with CONFIG_RUST=y by the same rustc version.
obj-m := kdt_rust_hello.o
KDIR ?= /lib/modules/$(shell uname -r)/build
all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
