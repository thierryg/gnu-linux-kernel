# SPDX-License-Identifier: GPL-2.0
# 22-vfio: no kernel module (vfio-pci is in-tree); the driver is user/vfio_edu.c.
KDIR ?= /opt/linux
USER_BINS := $(patsubst %.c,%,$(wildcard user/*.c))
CFLAGS ?= -O2 -g -Wall -Wextra -Wformat=2

all: modules user

modules:

user: $(USER_BINS)

user/%: user/%.c
	$(CC) $(CFLAGS) -o $@ $<

clean:
	rm -f $(USER_BINS)

.PHONY: all modules user clean
