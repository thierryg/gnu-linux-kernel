# SPDX-License-Identifier: BSD-3-Clause
# Makefile - build the drivers of the Driver Development Kit (Part XII).
#
#   make                    build every driver directory NN-name/ (modules + user/)
#   make 10-uart            build one driver, by its directory name ...
#   make uart               ... or by its name without the number
#   make clean              clean every driver directory
#   make list               list the driver directories
#   make KDIR=/opt/linux-kasan ...   build against another kernel tree
#
# Each NN-name/Makefile is self-contained (Kbuild part + `user` target), so
# `make -C NN-name KDIR=...` works as well, and a copied template keeps working
# outside the SDK.
KDIR ?= /opt/linux
export KDIR

DRIVERS := $(sort $(patsubst %/Makefile,%,$(wildcard [0-9][0-9]-*/Makefile)))

all: $(DRIVERS)

$(DRIVERS):
	$(MAKE) -C $@ KDIR=$(KDIR)

clean:
	@for d in $(DRIVERS); do $(MAKE) -s -C $$d KDIR=$(KDIR) clean; done

list:
	@for d in $(DRIVERS); do echo $$d; done

# Any other goal is taken as a short driver name: `make uart` -> 10-uart.
.DEFAULT:
	@d=$$(ls -d [0-9][0-9]-$@ 2>/dev/null | head -1); \
	if [ -z "$$d" ]; then echo "no driver '$@' (try: make list)" >&2; exit 2; fi; \
	$(MAKE) -C $$d KDIR=$(KDIR)

.PHONY: all clean list $(DRIVERS)
