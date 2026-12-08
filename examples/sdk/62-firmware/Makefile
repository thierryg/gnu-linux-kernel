# SPDX-License-Identifier: GPL-2.0
# 62-firmware: firmware loader (+ upload), device properties from a software
# node or a run-time device-tree overlay.
ifneq ($(KERNELRELEASE),)
obj-m += vfw.o vprop.o fw_board.o
# overlay support only exists with CONFIG_OF_OVERLAY (always a module here)
obj-m += $(if $(CONFIG_OF_OVERLAY),vprop_overlay.o)
else
KDIR ?= /opt/linux
DTC := $(shell command -v dtc 2>/dev/null)
FW := fw/example

all: modules user
modules:
	$(MAKE) -C $(KDIR) M=$(CURDIR) W=1 modules
# user programs + the firmware files the tests load (search path: ./fw)
user: user/mkvfw $(FW)/vfw.bin $(FW)/vprop-overlay.dtbo
user/mkvfw: user/mkvfw.c vfw.h
	$(CC) -O2 -Wall -Wextra -o $@ $<
$(FW)/vfw.bin: user/mkvfw
	mkdir -p $(FW)
	./user/mkvfw $@ 1 2 4096 > /dev/null
$(FW)/vprop-overlay.dtbo: vprop-overlay.dtso user/mkdtbo.py
	mkdir -p $(FW)
ifneq ($(DTC),)
	$(DTC) -@ -q -I dts -O dtb -o $@ $<
else
	python3 user/mkdtbo.py $@
endif
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
	rm -rf user/mkvfw fw
.PHONY: all modules user clean
endif
