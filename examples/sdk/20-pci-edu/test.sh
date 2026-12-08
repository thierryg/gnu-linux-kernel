#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 20-pci-edu: runs inside the lab VM (two edu functions in slot 0x10).
set -eu
. ./test-lib.sh
D=./20-pci-edu
sdk_begin sdkedu
A=0000:00:10.0
B=0000:00:10.1

sec "the device before the driver: a multi-function slot"
run "lspci -nn -d 1234:11e8"
run "lspci -vv -s $A | grep -E 'Region|MSI|Kernel|Interrupt'"
run "cat /sys/bus/pci/devices/$A/modalias"
run "modinfo -F alias $D/sdkedu.ko"

sec "load: both functions probed"
run insmod $D/sdkedu.ko
wait_for /dev/sdkedu1 || fail "no /dev/sdkedu1"
run "ls -l /dev/sdkedu*"
run "ls -l /sys/bus/pci/drivers/sdkedu/ | grep 0000"
run "cat /sys/bus/pci/devices/$A/irq_type /sys/bus/pci/devices/$A/devnode"
run "grep sdkedu /proc/interrupts"
run "grep -A1 -i 'fea00000\|sdkedu' /proc/iomem | grep sdkedu"
run "lspci -vv -s $A | grep -E 'MSI:|Kernel driver'"

sec "sysfs: factorial through an attribute"
run "echo 10 > /sys/bus/pci/devices/$A/factorial; cat /sys/bus/pci/devices/$A/factorial"
check "10! = 3628800" '[ "$(cat /sys/bus/pci/devices/$A/factorial)" = 3628800 ]'

sec "C test program on each function"
run $D/user/sdkedu_test /dev/sdkedu0
run $D/user/sdkedu_test /dev/sdkedu1
run "printf 'shell data' | dd of=/dev/sdkedu1 bs=10 seek=1 status=none; dd if=/dev/sdkedu1 bs=10 skip=1 count=1 status=none; echo"
run cat /sys/bus/pci/devices/$A/irqs /sys/bus/pci/devices/$B/irqs

sec "runtime PM: allowed by user space, autosuspend 100 ms"
P=/sys/bus/pci/devices/$A/power
run cat $P/control $P/runtime_status
run "echo auto > $P/control"
sleep 0.4
run cat $P/runtime_status
check "suspended" '[ "$(cat $P/runtime_status)" = suspended ]'
run "echo 5 > /sys/bus/pci/devices/$A/factorial; cat /sys/bus/pci/devices/$A/factorial"
run cat $P/runtime_status

sec "unbind while a file is open: the driver keeps its object alive"
run "exec 3</dev/sdkedu0; echo $A > /sys/bus/pci/drivers/sdkedu/unbind; dd bs=4 count=1 status=none <&3; echo dd status \$?; exec 3<&-"
run "echo $A > /sys/bus/pci/drivers/sdkedu/bind"
wait_for /dev/sdkedu0
run "ls /dev/sdkedu*"

sec "remove and rescan the PCI function"
run "echo 1 > /sys/bus/pci/devices/$B/remove"
run "ls /dev/sdkedu*"
run "echo 1 > /sys/bus/pci/rescan"
wait_for /sys/bus/pci/devices/$B/driver
run "ls /dev/sdkedu*"
run rmmod sdkedu
sdk_end
