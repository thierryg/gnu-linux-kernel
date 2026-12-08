#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 12-parport: runs inside the lab VM; QEMU's isa-parallel port at
# 0x378 writes every strobed byte to /work/sdk-lp0.out.
set -eu
. ./test-lib.sh
D=./12-parport
OUT=/work/sdk-lp0.out
sdk_begin sdkpp 'sdkpp|parport|ppdev'

sec "the port: parport_pc probes the legacy I/O range"
run modprobe parport_pc
wait_for /sys/class/parport 2>/dev/null || true
run "ls /sys/bus/parport/devices/"
run "cat /proc/sys/dev/parport/parport0/base-addr /proc/sys/dev/parport/parport0/modes"
run "grep parport /proc/ioports | sed 's/^ *//'"

sec "the client driver"
run insmod $D/sdkpp.ko
wait_for /dev/sdkpp || fail "no /dev/sdkpp"
run "ls /sys/bus/parport/devices/ /sys/bus/parport/drivers/"
run cat /sys/class/misc/sdkpp/status
run "printf 'hello, parallel port\\n' > /dev/sdkpp"
run cat /sys/class/misc/sdkpp/bytes
sleep 0.2
run cat $OUT
check "the bytes reached the QEMU port" 'grep -q "hello, parallel port" $OUT'

sec "user space through ppdev (shares the port with sdkpp)"
run modprobe ppdev
wait_for /dev/parport0
run "$D/user/ppdev_test /dev/parport0 'from ppdev'"
run "printf 'sdkpp again\\n' > /dev/sdkpp"
sleep 0.2
run cat $OUT
check "ppdev output" 'grep -q "from ppdev" $OUT'

sec "unload"
run rmmod sdkpp ppdev parport_pc
sdk_end
