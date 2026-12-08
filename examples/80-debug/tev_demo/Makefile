# SPDX-License-Identifier: GPL-2.0
# The file that defines CREATE_TRACE_POINTS includes the trace header
# through <trace/define_trace.h>, which must find it: add our directory.
obj-m += tev_demo.o
CFLAGS_tev_demo.o := -I$(src)
KDIR ?= /opt/linux
all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) W=1 modules
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
