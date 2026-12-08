#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 30-i2c: runs inside the lab VM. i2c-stub plays the chip.
set -eu
. ./test-lib.sh
D=./30-i2c
sdk_begin sdki2c 'sdki2c|i2c'

sec "the bus: i2c-stub answers at 0x48 (our sensor) and 0x49 (a wrong chip)"
run modprobe i2c-dev
run modprobe i2c-stub chip_addr=0x48,0x49
B=$(grep -l "SMBus stub" /sys/bus/i2c/devices/i2c-*/name | sed 's|.*/i2c-\([0-9]*\)/name|\1|')
echo "stub adapter: i2c-$B"
run "i2cdetect -l | grep stub"
run "i2cset -y $B 0x48 0x00 0x17; i2cset -y $B 0x48 0x01 0x80; i2cset -y $B 0x48 0x03 0x50; i2cset -y $B 0x48 0x0f 0x5a"
run "i2cdump -y -r 0x00-0x0f $B 0x48 b"

sec "instantiate from user space (new_device), probe, hwmon"
run insmod $D/sdki2c.ko
run "echo sdki2c 0x48 > /sys/bus/i2c/devices/i2c-$B/new_device"
S=/sys/bus/i2c/devices/$B-0048
wait_for $S/driver || fail "not bound"
H=$(ls -d $S/hwmon/hwmon* | head -1)
run "ls $S; ls $H"
run "cat $H/name $H/temp1_input $H/temp1_max"
check "23.5 C" '[ "$(cat $H/temp1_input)" = 23500 ]'
run "echo 70000 > $H/temp1_max; cat $H/temp1_max"
run "cat /sys/kernel/debug/regmap/$B-0048/registers"

sec "runtime PM: SHUTDOWN after 1 s idle, restored on access"
sleep 1.5
run cat $S/power/runtime_status
run "i2cget -f -y $B 0x48 0x02"
check "chip in shutdown" '[ "$(i2cget -f -y $B 0x48 0x02)" = 0x01 ]'
run "i2cset -f -y $B 0x48 0x00 0x19; cat $H/temp1_input"
run "i2cget -f -y $B 0x48 0x02; i2cget -f -y $B 0x48 0x03"
run cat $S/power/runtime_status

sec "user space next to the driver: i2c-dev"
run $D/user/i2c_smbus /dev/i2c-$B 0x48

sec "a chip that does not identify: probe fails cleanly"
run "echo sdki2c 0x49 > /sys/bus/i2c/devices/i2c-$B/new_device"
sleep 0.2
check "0x49 not bound" '[ ! -e /sys/bus/i2c/devices/$B-0049/driver ]'
run "echo 0x49 > /sys/bus/i2c/devices/i2c-$B/delete_device"

sec "remove"
run "echo 0x48 > /sys/bus/i2c/devices/i2c-$B/delete_device"
run rmmod sdki2c i2c-stub
sdk_end
