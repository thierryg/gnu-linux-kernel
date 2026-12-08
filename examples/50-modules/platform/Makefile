# SPDX-License-Identifier: GPL-2.0
# Two modules from one directory: the driver and the "board" that
# instantiates the devices.
obj-m += kdt_sensor_drv.o kdt_sensor_dev.o
KDIR ?= /lib/modules/$(shell uname -r)/build
all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
