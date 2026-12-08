#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 53-hwmon: runs inside the lab VM, from /work/examples/sdk.
# The standard hwmon sysfs ABI: values, limits, labels, alarms with poll()
# notification, pwm manual/automatic mode, input validation, runtime PM.
set -eu
. ./test-lib.sh
D=./53-hwmon
sdk_begin vhwmon 'vhwmon'
mountpoint -q /sys/kernel/debug || mount -t debugfs none /sys/kernel/debug
DBG=/sys/kernel/debug/vhwmon
PM=/sys/bus/platform/devices/vhwmon/power

sec "load and list the attributes created by the hwmon core"
run insmod $D/vhwmon.ko
H=/sys/class/hwmon/$(basename "$(ls -d /sys/bus/platform/devices/vhwmon/hwmon/hwmon*)")
run "ls $H"
run $D/user/hwmon_dump vhwmon

sec "runtime PM: suspended 200 ms after the last access"
sleep 0.5
run cat $PM/runtime_status
run cat $H/temp1_input
run cat $PM/runtime_status
check "resumed by the read" '[ "$(cat $PM/runtime_status)" = active ]'

sec "temperature alarm with hysteresis, notified through poll()"
$D/user/hwmon_dump vhwmon -w temp1_max_alarm 5 > /tmp/w.out 2>&1 &
pid=$!
sleep 0.3
run "echo 75000 > $DBG/temp1"
run "wait $pid"
echo "\$ $D/user/hwmon_dump vhwmon -w temp1_max_alarm 5"
cat /tmp/w.out
run "echo 68000 > $DBG/temp1"
run cat $H/temp1_input $H/temp1_max_alarm
check "alarm stays set above max_hyst" '[ "$(cat $H/temp1_max_alarm)" = 1 ]'
run "echo 60000 > $DBG/temp1"
run cat $H/temp1_input $H/temp1_max_alarm
check "alarm clears below max_hyst" '[ "$(cat $H/temp1_max_alarm)" = 0 ]'

sec "limits are clamped to the register range"
run "echo 500000 > $H/temp2_max"
run cat $H/temp2_max
expect_fail "echo abc > $H/temp2_max"

sec "pwm: manual mode, then automatic (follows temp1)"
run "echo 51 > $H/pwm1"
run cat $H/pwm1 $H/fan1_input $H/fan1_min $H/fan1_min_alarm
run "echo 700 > $H/fan1_min"
run cat $H/fan1_min_alarm
check "fan below its minimum" '[ "$(cat $H/fan1_min_alarm)" = 1 ]'
run "echo 2 > $H/pwm1_enable"
run "echo 55000 > $DBG/temp1"
run cat $H/pwm1 $H/fan1_input
expect_fail "echo 100 > $H/pwm1"
expect_fail "echo 3 > $H/pwm1_enable"
expect_fail "echo 256 > $H/pwm1"
run "echo 1 > $H/pwm1_enable"
run "echo 2500 > $H/update_interval"
run cat $H/update_interval

sec "unload"
run rmmod vhwmon
check "hwmon device gone" '[ ! -e $H ]'
sdk_end
