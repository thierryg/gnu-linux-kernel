# SPDX-License-Identifier: GPL-2.0
# 54-watchdog: watchdog_device driver (hrtimer-backed), WDIOC_* test program
ifneq ($(KERNELRELEASE),)
obj-m += vwdt.o
else
KDIR ?= /opt/linux
USER_PROGS := user/wdt_test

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
