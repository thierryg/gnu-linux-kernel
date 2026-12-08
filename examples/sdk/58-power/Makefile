# SPDX-License-Identifier: GPL-2.0
# 58-power: regulator provider + consumer, power_supply battery/AC,
# thermal zone + cooling device, and the board module creating them.
ifneq ($(KERNELRELEASE),)
# Each template is built only if its framework is enabled in the kernel
# (CONFIG_* symbols come from $(KDIR)/include/config/auto.conf).
# (obj-$(CONFIG_X) would give obj-y for =y: always build modules here).
obj-m += $(if $(CONFIG_REGULATOR),vreg.o vreg_consumer.o)
obj-m += $(if $(CONFIG_POWER_SUPPLY),vbat.o)
obj-m += $(if $(CONFIG_THERMAL),vthermal.o)
obj-m += power_board.o
else
KDIR ?= /opt/linux

all: modules user
modules:
	$(MAKE) -C $(KDIR) M=$(CURDIR) W=1 modules
user:
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
.PHONY: all modules user clean
endif
