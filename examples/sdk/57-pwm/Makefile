# SPDX-License-Identifier: GPL-2.0
# 57-pwm: pwm_chip provider with waveform ops, PWM consumer, board file
ifneq ($(KERNELRELEASE),)
obj-m += vpwm.o vpwm_consumer.o vpwm_board.o
else
KDIR ?= /opt/linux
USER_PROGS := user/pwm_cdev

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
