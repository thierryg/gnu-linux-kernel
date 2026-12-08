# SPDX-License-Identifier: GPL-2.0
# 61-drm: minimal atomic KMS driver (GEM shmem, virtual connector, vblank timer).
ifneq ($(KERNELRELEASE),)
obj-m += vdrm.o
else
KDIR ?= /opt/linux
USER_PROGS := user/kmstest

all: modules user
modules:
	$(MAKE) -C $(KDIR) M=$(CURDIR) W=1 modules
user: $(USER_PROGS)
user/%: user/%.c
	$(CC) -O2 -Wall -Wextra -o $@ $<
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
	rm -f $(USER_PROGS)
.PHONY: all modules user clean
endif
