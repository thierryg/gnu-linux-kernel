#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 57-pwm: runs inside the lab VM, from /work/examples/sdk.
# PWM provider with waveform callbacks: sysfs export ABI, rounding, the
# kernel consumer (buzzer) bound through DT nodes added at run time, the
# /dev/pwmchipN character device, and runtime PM tied to channel requests.
set -eu
. ./test-lib.sh
D=./57-pwm
sdk_begin vpwm 'vpwm|pwm'

sec "load the provider, the consumer and the board"
run insmod $D/vpwm.ko
run insmod $D/vpwm_consumer.ko
run insmod $D/vpwm_board.ko
wait_for /sys/bus/platform/drivers/vpwm-consumer/buzzer || fail "buzzer not bound"
run "ls /sys/firmware/devicetree/base"
run "ls /sys/firmware/devicetree/base/buzzer"
run "od -An -tx4 --endian=big /sys/firmware/devicetree/base/buzzer/pwms"
PDEV=/sys/bus/platform/devices/pwm-controller
CHIP=$(ls $PDEV/pwm/)
P=/sys/class/pwm/$CHIP
REGS=/sys/kernel/debug/pwm-controller/regs
PM=$PDEV/power
run "ls $P"
run cat $P/npwm
run "cat /sys/kernel/debug/pwm"
run cat $PM/runtime_status
check "active while the buzzer holds channel 1" '[ "$(cat $PM/runtime_status)" = active ]'

sec "sysfs export ABI: channel 0, 1 ms period, 1/3 duty"
run "echo 0 > $P/export"
wait_for $P/pwm0/enable
run "ls $P/pwm0"
run "echo 1000000 > $P/pwm0/period"
run "echo 333333 > $P/pwm0/duty_cycle"
run "echo 1 > $P/pwm0/enable"
run "grep . $P/pwm0/period $P/pwm0/duty_cycle $P/pwm0/polarity $P/pwm0/enable"
run "grep ch0 $REGS"
check "duty rounded down to 100 ns ticks" 'grep -q "ch0 PERIOD 10000 DUTY  3333" $REGS'
run "grep -A2 pwm-0 /sys/kernel/debug/pwm"
run "echo 0 > $P/pwm0/enable"
run "echo inversed > $P/pwm0/polarity"
run "echo 1 > $P/pwm0/enable"
run "grep . $P/pwm0/polarity $P/pwm0/duty_cycle"
run "grep ch0 $REGS"
run "echo 0 > $P/pwm0/enable"
run "echo 0 > $P/unexport"

sec "kernel consumer: the buzzer on channel 1"
B=/sys/bus/platform/devices/buzzer
run "echo 440 > $B/tone_hz"
run cat $B/tone_hz
run "grep ch1 $REGS"
run "echo 15000 > $B/tone_hz"
run cat $B/tone_hz
run "echo 10 > $B/volume"
run "grep ch1 $REGS"
run "echo 25 > $B/tone_hz"
run cat $B/tone_hz
run "grep ch1 $REGS"
expect_fail "/bin/echo 5 > $B/tone_hz"
run "echo 0 > $B/tone_hz"
run "cat /sys/kernel/debug/pwm"

sec "character device /dev/$CHIP (PWM_IOCTL_*)"
run ls -l /dev/$CHIP
run $D/user/pwm_cdev /dev/$CHIP 2 1234567 333333 100000
run "grep ch2 $REGS"
expect_fail "$D/user/pwm_cdev /dev/$CHIP 1 1000000 500000 0"

sec "runtime PM: no channel requested -> suspended after 100 ms"
run "echo buzzer > /sys/bus/platform/drivers/vpwm-consumer/unbind"
sleep 0.3
run cat $PM/runtime_status
check "suspended" '[ "$(cat $PM/runtime_status)" = suspended ]'
run "echo buzzer > /sys/bus/platform/drivers/vpwm-consumer/bind"
run cat $PM/runtime_status

sec "unload"
run rmmod vpwm_board
run rmmod vpwm_consumer
run rmmod vpwm
sdk_end
