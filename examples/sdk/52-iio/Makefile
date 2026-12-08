# SPDX-License-Identifier: GPL-2.0
# 52-iio: virtual IIO accelerometer/ADC with triggered buffer.
ifneq ($(KERNELRELEASE),)
obj-m += viio.o
else
KDIR ?= /opt/linux
USER_PROGS := user/iio_read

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
