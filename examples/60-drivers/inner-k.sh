#!/bin/sh
# inner-k.sh - runs inside the KASAN kernel (/opt/linux-kasan): the same
# drivers, built for that kernel in $K, exercised once more, then the log
# is searched for KASAN / lockdep / refcount reports.
# SPDX-License-Identifier: BSD-3-Clause
set -u
E=/work/examples/60-drivers
K=${K:-/tmp/kasan}
cd "$E"
x() { echo "\$ $*"; sh -c "$*" 2>&1; rc=$?; [ $rc -eq 0 ] || echo "[exit status $rc]"; }
q() { sh -c "$*" >/dev/null 2>&1 || echo "FAILED: $*"; }
dmesg -C
x "uname -r; zcat /proc/config.gz | grep -E '^CONFIG_KASAN(_GENERIC|_INLINE)?='"
q "insmod $K/fmsg.ko; echo a > /dev/fmsg0; cat /dev/fmsg0; rmmod fmsg"
q "insmod $K/ring.ko; user/ring_test; rmmod ring"
q "insmod $K/miscmem.ko; user/miscmem_test; rmmod miscmem"
q "insmod $K/kramdisk.ko; dd if=/dev/urandom of=/dev/kramdisk0 bs=1M count=16 oflag=direct; mkfs.ext4 -q /dev/kramdisk0; e2fsck -fn /dev/kramdisk0; rmmod kramdisk"
q "insmod $K/ttyloop.ko; user/tty_test; rmmod ttyloop"
d=$(dirname "$(grep -l 0x11e8 /sys/bus/pci/devices/*/device)")
q "insmod $K/edu.ko; echo 10 > $d/factorial; echo 2048 > $d/dma_test; echo 1 > $d/raise_irq; rmmod edu"
q "sh scripts/usb-gadget-loopback.sh up; insmod $K/lbusb.ko; sleep 2; user/lbusb_test; sh scripts/usb-gadget-loopback.sh down; rmmod lbusb"
x "dmesg | grep -cE 'out-of-tree|registered|kramdisk|edu|lbusb|ttyloop'"
x "dmesg | grep -iE 'kasan|bug:|warning|lockdep|circular|refcount_t|leak' || echo 'no KASAN, lockdep or refcount report'"
