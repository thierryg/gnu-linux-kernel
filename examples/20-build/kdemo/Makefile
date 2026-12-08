# SPDX-License-Identifier: GPL-2.0
#
# drivers/misc/kdemo/Makefile: the composite object kdemo.o is made of
# kdemo_main.o plus kdemo_stats.o when CONFIG_KDEMO_STATS=y.
obj-$(CONFIG_KDEMO)		+= kdemo.o
kdemo-y				:= kdemo_main.o
kdemo-$(CONFIG_KDEMO_STATS)	+= kdemo_stats.o

# Flags for every object of this directory only.
ccflags-y			+= -DKDEMO_BUILD_DIR=\"$(src)\"
