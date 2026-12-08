# SPDX-License-Identifier: BSD-3-Clause
APP := ufunc
include ../common.mk
all: ucalc
ucalc: ucalc.c
	$(CC) -O2 -g -Wall -Wextra -o $@ $<
clean: clean-ucalc
clean-ucalc:
	rm -f ucalc
