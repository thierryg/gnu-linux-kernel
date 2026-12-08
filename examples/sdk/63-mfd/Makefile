# SPDX-License-Identifier: GPL-2.0
# 63-mfd: MFD core (shared regmap + nested-thread irq domain) and its cells:
# GPIO, LED, hwmon, extcon.
ifneq ($(KERNELRELEASE),)
# CONFIG_MFD_CORE is a hidden symbol, set only when some in-tree MFD driver
# selects it. If the kernel lacks it (the lab kernel did), the lab builds the
# kernel's own drivers/mfd/mfd-core.c as lab_mfd_core.ko (copied below).
obj-m += $(if $(CONFIG_MFD_CORE),,lab_mfd_core.o)
obj-m += vmfd_core.o vmfd_gpio.o vmfd_led.o vmfd_hwmon.o vmfd_board.o
obj-m += $(if $(CONFIG_EXTCON),vmfd_extcon.o)
else
KDIR ?= /opt/linux
MFDSRC := $(firstword $(wildcard $(KDIR)/source/drivers/mfd/mfd-core.c \
			$(KDIR)/drivers/mfd/mfd-core.c))

all: modules user
modules:
	@if ! grep -qE '^CONFIG_MFD_CORE=[ym]' $(KDIR)/.config; then \
		echo "CONFIG_MFD_CORE unset: building $(MFDSRC) as lab_mfd_core.ko"; \
		cp $(MFDSRC) lab_mfd_core.c; fi
	$(MAKE) -C $(KDIR) M=$(CURDIR) W=1 modules
user:
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
	rm -f lab_mfd_core.c
.PHONY: all modules user clean
endif
