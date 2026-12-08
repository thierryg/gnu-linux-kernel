# SPDX-License-Identifier: GPL-2.0
# 56-led: LED class driver, custom LED trigger, backlight driver, board file
ifneq ($(KERNELRELEASE),)
obj-m += vled.o ledtrig_sdk.o vbacklight.o vled_board.o
else
KDIR ?= /opt/linux
USER_PROGS := 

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
