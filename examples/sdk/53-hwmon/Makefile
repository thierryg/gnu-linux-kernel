# SPDX-License-Identifier: GPL-2.0
# 53-hwmon: virtual hwmon temperature/fan/PWM sensor.
ifneq ($(KERNELRELEASE),)
obj-m += vhwmon.o
else
KDIR ?= /opt/linux
USER_PROGS := user/hwmon_dump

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
