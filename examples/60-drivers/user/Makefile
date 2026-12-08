# SPDX-License-Identifier: BSD-3-Clause
CFLAGS ?= -O2 -Wall -Wextra -Werror
PROGS = ring_test ring_ioctl miscmem_test lbusb_test tty_test uevent_listen blk_ioctl

all: $(PROGS)

ring_test: ring_test.c ../ring/ring_ioctl.h
	$(CC) $(CFLAGS) -o $@ $< -lpthread

ring_ioctl: ring_ioctl.c ../ring/ring_ioctl.h
	$(CC) $(CFLAGS) -o $@ $<

clean:
	rm -f $(PROGS)
