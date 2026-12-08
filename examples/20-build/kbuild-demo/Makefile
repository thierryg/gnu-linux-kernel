# SPDX-License-Identifier: GPL-2.0
# Convenience wrapper: "make" builds against the running kernel (or KDIR).
KDIR ?= /lib/modules/$(shell uname -r)/build

all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean

compile_commands.json:
	$(MAKE) -C $(KDIR) M=$(CURDIR) compile_commands.json

.PHONY: all clean compile_commands.json
