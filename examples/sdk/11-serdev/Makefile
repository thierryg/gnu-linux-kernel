# SPDX-License-Identifier: GPL-2.0
# Makefile of an SDK driver: Kbuild part (read by the kernel build system when
# KERNELRELEASE is set) and a normal part (`make`, `make user`, `make clean`).
#
#   make KDIR=/opt/linux          modules (W=1) + user-space programs
#   make modules / make user      one half only

# --- Kbuild ---------------------------------------------------------------
# A serdev client driver, and a module that describes it in the device tree.
obj-m += sdkserdev.o
obj-m += sdkserdev_dt.o

ifeq ($(KERNELRELEASE),)
# --- normal make ----------------------------------------------------------
KDIR ?= /opt/linux
USER_BINS := $(patsubst %.c,%,$(wildcard user/*.c))
CFLAGS ?= -O2 -g -Wall -Wextra -Wformat=2 -I$(CURDIR)

all: modules user

# The serdev device hangs on a port of the 10-uart driver: build it too.
modules:
	$(MAKE) -C $(CURDIR)/../10-uart KDIR=$(KDIR) modules
	$(MAKE) -C $(KDIR) M=$(CURDIR) W=1 modules

user: $(USER_BINS)

user/%: user/%.c
	$(CC) $(CFLAGS) -o $@ $<

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
	rm -f $(USER_BINS)

.PHONY: all modules user clean
endif
