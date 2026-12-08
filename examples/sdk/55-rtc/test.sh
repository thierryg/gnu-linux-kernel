#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 55-rtc: runs inside the lab VM, from /work/examples/sdk.
# Loads vrtc, reads the RTC class sysfs ABI, drives /dev/rtcN with the
# ioctls (rtc_test), busybox hwclock and rtcwake, and the calibration offset.
set -eu
. ./test-lib.sh
D=./55-rtc
sdk_begin vrtc 'vrtc|rtc'

sec "load the driver: a second RTC next to the CMOS one"
run ls /sys/class/rtc
run insmod $D/vrtc.ko
RTC=$(ls /sys/bus/platform/devices/vrtc/rtc/)
S=/sys/class/rtc/$RTC
echo "vrtc is $RTC"
run "ls $S"
run "grep . $S/name $S/date $S/time $S/since_epoch $S/max_user_freq \
$S/hctosys $S/range $S/offset"
try "cat $S/wakealarm"

sec "ioctls: features, set/read time, alarm, update interrupts"
run $D/user/rtc_test /dev/$RTC
run cat $S/date $S/time

sec "busybox hwclock: read, then write the system time to the RTC (UTC)"
run busybox hwclock -u -r -f /dev/$RTC
run busybox hwclock -u -w -f /dev/$RTC
run "echo since_epoch \$(cat $S/since_epoch) date \$(date +%s)"
check "systohc set the RTC" \
	'dt=$(( $(date +%s) - $(cat $S/since_epoch) )); [ ${dt#-} -le 2 ]'

sec "wakealarm via sysfs and rtcwake (mode no: set the alarm, do not sleep)"
run "echo +3 > $S/wakealarm"
run cat $S/wakealarm
run "echo 0 > $S/wakealarm"
run rtcwake -d $RTC -m no -s 5
run "cat $S/wakealarm"
run "cat /proc/driver/rtc | head -6"

sec "calibration offset (ppb, 100 ppb steps, +-50000)"
run "echo 1234 > $S/offset"
run cat $S/offset
check "rounded to 100 ppb" '[ "$(cat $S/offset)" = 1200 ]'
expect_fail "/bin/echo 999999 > $S/offset"

sec "unload"
run rmmod vrtc
sdk_end
