# SPDX-License-Identifier: GPL-2.0
# 60-v4l2: minimal V4L2 capture driver (videobuf2 vmalloc, controls, test pattern).
ifneq ($(KERNELRELEASE),)
obj-m += vvid.o
else
KDIR ?= /opt/linux
USER_PROGS := user/vidtest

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
