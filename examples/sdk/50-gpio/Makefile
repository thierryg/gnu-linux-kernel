# SPDX-License-Identifier: GPL-2.0
# 50-gpio: virtual GPIO controller (gpio_chip + irq_chip), consumer, board file.
ifneq ($(KERNELRELEASE),)
obj-m += vgpio.o vgpio_consumer.o vgpio_board.o
else
KDIR ?= /opt/linux
USER_PROGS := user/gpio_edge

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
