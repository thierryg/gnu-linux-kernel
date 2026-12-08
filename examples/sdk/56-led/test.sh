#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 56-led: runs inside the lab VM, from /work/examples/sdk.
# LED class (names from firmware properties, brightness, hardware blink with
# software fallback, timer/heartbeat/pattern triggers), a custom trigger
# registered after the LED that names it as default, and a backlight.
set -eu
. ./test-lib.sh
D=./56-led
sdk_begin vled 'vled|vbacklight|sdk-pulse|leds'
L=/sys/class/leds
R=/sys/kernel/debug/vled/regs

sec "load the drivers, then the board (software nodes)"
run insmod $D/vled.ko
run insmod $D/vbacklight.ko
run insmod $D/vled_board.ko
wait_for $L/red:status || fail "LEDs not registered"
run "ls $L"
run "grep . $L/*:*/max_brightness"
check "max-brightness property honored" \
	'[ "$(cat $L/blue:indicator/max_brightness)" = 15 ]'

sec "brightness: the class calls brightness_set_blocking"
run "echo 255 > $L/red:status/brightness"
run "echo 7 > $L/blue:indicator/brightness"
run "echo 99 > $L/blue:indicator/brightness"
sleep 0.1	# brightness_set_blocking runs from the LED workqueue
run cat $L/blue:indicator/brightness
check "clamped to max_brightness" '[ "$(cat $L/blue:indicator/brightness)" = 15 ]'
run cat $R

sec "timer trigger: hardware blink (blink_set), then software fallback"
run "modprobe ledtrig-timer"
run cat $L/red:status/trigger
run "echo timer > $L/red:status/trigger"
run "ls $L/red:status"
run cat $L/red:status/delay_on $L/red:status/delay_off
run "echo 120 > $L/red:status/delay_on"
run cat $L/red:status/delay_on
check "rounded by the blink engine" '[ "$(cat $L/red:status/delay_on)" = 100 ]'
run "grep ch0 $R"
run "echo 20 > $L/red:status/delay_on"
run "echo 20 > $L/red:status/delay_off"
run cat $L/red:status/delay_on $L/red:status/delay_off
w1=$(sed -n 's/bus writes //p' $R); sleep 1; w2=$(sed -n 's/bus writes //p' $R)
echo "bus writes in 1 s with the software blink timer: $((w2 - w1))"
check "software blink drives the LED" '[ $((w2 - w1)) -ge 10 ]'

sec "heartbeat and pattern triggers (software, through the workqueue)"
run "modprobe ledtrig-heartbeat"
run "echo heartbeat > $L/red:status/trigger"
sleep 1
run "grep ch0 $R"
run "modprobe ledtrig-pattern"
run "echo pattern > $L/red:status/trigger"
run "echo '255 200 255 0 0 200 0 0' > $L/red:status/pattern"
run "echo 2 > $L/red:status/repeat"
run cat $L/red:status/pattern $L/red:status/repeat
sleep 1
run "echo none > $L/red:status/trigger"
run cat $L/red:status/brightness

sec "custom trigger: loaded after the LED whose default trigger it is"
run cat $L/green:activity/trigger
run insmod $D/ledtrig_sdk.ko
run "grep -o '\[sdk-pulse\]' $L/green:activity/trigger"
run "ls $L/green:activity"
run "echo 50 > $L/green:activity/period_ms"
run "echo 3 > $L/green:activity/pulse"
sleep 0.6
run cat $L/green:activity/count
check "3 pulses" '[ "$(cat $L/green:activity/count)" = 3 ]'
expect_fail "/bin/echo 0 > $L/green:activity/pulse"
run "echo sdk-pulse > $L/blue:indicator/trigger"
run "echo none > $L/blue:indicator/trigger"
check "trigger attributes removed" '[ ! -e $L/blue:indicator/pulse ]'

sec "backlight class"
B=/sys/class/backlight/vbacklight
run "ls $B"
run "grep . $B/type $B/scale $B/max_brightness $B/brightness \
$B/actual_brightness $B/bl_power"
run "echo 100 > $B/brightness"
run cat $B/actual_brightness
check "duty programmed" '[ "$(cat $B/actual_brightness)" = 100 ]'
run "echo 4 > $B/bl_power"
run cat $B/actual_brightness
check "powered down reads 0" '[ "$(cat $B/actual_brightness)" = 0 ]'
run "echo 0 > $B/bl_power"
expect_fail "/bin/echo 2000 > $B/brightness"

sec "unload (the trigger first: LEDs attached to it are detached)"
run rmmod ledtrig_sdk
run cat $L/green:activity/trigger
run rmmod vled_board
run rmmod vbacklight
run rmmod vled
sdk_end
