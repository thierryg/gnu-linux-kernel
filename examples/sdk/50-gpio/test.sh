#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 50-gpio: runs inside the lab VM, from /work/examples/sdk.
# Loads the vgpio controller, its consumer and the board module, then
# exercises the chip with libgpiod v2 tools, the raw cdev ioctls (gpio_edge),
# the consumer's IRQ path and runtime PM.
set -eu
. ./test-lib.sh
D=./50-gpio
sdk_begin vgpio 'vgpio|gpio'
mountpoint -q /sys/kernel/debug || mount -t debugfs none /sys/kernel/debug
DBG=/sys/kernel/debug/vgpio
CONS=/sys/bus/platform/devices/vgpio-consumer
PM=/sys/bus/platform/devices/vgpio/power
DRV=/sys/bus/platform/drivers/vgpio-consumer
inject() { run "echo '$1 $2' > $DBG/inject"; }

sec "load: provider, consumer, then the board code that creates the devices"
run "modinfo -F alias $D/vgpio.ko"
run insmod $D/vgpio.ko
run insmod $D/vgpio_consumer.ko
run insmod $D/vgpio_board.ko
wait_for $CONS/driver || fail "consumer not bound"
CHIP=$(basename "$(ls -d /sys/bus/platform/devices/vgpio/gpiochip*)")
run gpiodetect
run gpioinfo -c $CHIP

sec "outputs: gpioset sets out5 then exits, the latch keeps the value"
run gpioset -c $CHIP -t 0 out5=1
run cat $DBG/regs

sec "inputs: the outside world drives in1 high"
inject 1 1
run gpioget -c $CHIP in1
check "in1 reads 1" '[ "$(gpioget --numeric -c $CHIP in1)" = 1 ]'

sec "edge events through the raw GPIO v2 ioctls"
$D/user/gpio_edge /dev/$CHIP 1 2 > /tmp/edge.out 2>&1 &
pid=$!
sleep 0.5
inject 1 0
sleep 0.2
inject 1 1
rc=0; wait $pid || rc=$?
echo "\$ $D/user/gpio_edge /dev/$CHIP 1 2"
cat /tmp/edge.out
check "gpio_edge saw 2 edges" '[ $rc = 0 ]'

sec "consumer: button (line 0) drives the LED (line 4) from its IRQ thread"
inject 0 1
sleep 0.1
run cat $CONS/presses $CONS/led
inject 0 0
sleep 0.1
run cat $CONS/led
check "LED follows the button" '[ "$(cat $CONS/led)" = 0 ]'
inject 0 1
sleep 0.1
run cat $CONS/presses
check "2 presses counted" '[ "$(cat $CONS/presses)" = 2 ]'
run "grep vgpio /proc/interrupts"
run sh $D/gpio-inventory.sh
expect_fail "gpioset -c $CHIP -t 0 button=1"

sec "runtime PM: active while a line is requested, suspended 100 ms after"
run cat $PM/runtime_status $PM/autosuspend_delay_ms
run "echo vgpio-consumer > $DRV/unbind"
sleep 0.3
run cat $PM/runtime_status
check "suspended without users" '[ "$(cat $PM/runtime_status)" = suspended ]'
echo "\$ gpiomon -c $CHIP in2 &"
gpiomon -c $CHIP in2 > /dev/null &
mon=$!
sleep 0.3
run cat $PM/runtime_status
check "active while gpiomon holds in2" '[ "$(cat $PM/runtime_status)" = active ]'
kill $mon; wait $mon 2>/dev/null || true
sleep 0.3
run cat $PM/runtime_status
run "echo vgpio-consumer > $DRV/bind"
run cat $PM/runtime_status $PM/runtime_suspended_time
# System sleep is not run: freezing tasks hangs the virtme-ng guest (9p root).

sec "unload"
run rmmod vgpio_board
run rmmod vgpio_consumer
run rmmod vgpio
check "no device left" '[ ! -e /sys/bus/platform/devices/vgpio ]'
sdk_end
