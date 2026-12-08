# SPDX-License-Identifier: GPL-2.0
# 55-rtc: rtc_class_ops driver (seconds counter + alarm), RTC ioctl test program
ifneq ($(KERNELRELEASE),)
obj-m += vrtc.o
else
KDIR ?= /opt/linux
USER_PROGS := user/rtc_test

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
