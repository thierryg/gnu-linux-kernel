#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 63-mfd: runs inside the lab VM, from /work/examples/sdk.
# MFD core + cells: shared regmap (with cache), nested threaded IRQs,
# GPIO / LED / hwmon / extcon cells driven by the simulated chip.
set -eu
. ./test-lib.sh
D=./63-mfd
sdk_begin mfd 'vmfd'
mountpoint -q /sys/kernel/debug || mount -t debugfs none /sys/kernel/debug
DBG=/sys/kernel/debug/vmfd
P=/sys/bus/platform/devices

sec "load the cell drivers, the core, then the board"
MODS=""
if [ -f $D/lab_mfd_core.ko ]; then
	echo "(this kernel has no CONFIG_MFD_CORE: loading its mfd-core.c as a module)"
	run insmod $D/lab_mfd_core.ko
	MODS="lab_mfd_core"
fi
for m in vmfd_gpio vmfd_led vmfd_hwmon vmfd_extcon vmfd_core; do
	if [ -f $D/$m.ko ]; then
		run insmod $D/$m.ko
		MODS="$m $MODS"
	else
		echo "SKIP $m.ko: framework not enabled in this kernel"
	fi
done
run modinfo -F alias $D/vmfd_gpio.ko
run insmod $D/vmfd_board.ko
wait_for $P/vmfd/driver || fail "vmfd not bound"
sleep 0.3
run "ls -d $P/vmfd/vmfd-*"
run "for d in $P/vmfd-*; do echo \${d##*/} '->' \
	\$(basename \$(readlink \$d/driver)); done"
run "ls /sys/kernel/debug/regmap/"
RM=$(ls -d /sys/kernel/debug/regmap/*vmfd* | head -1)
run cat $RM/registers

sec "GPIO cell (can_sleep chip behind the regmap)"
CHIP=$(basename "$(ls -d $P/vmfd-gpio*/gpiochip*)")
run gpioinfo -c $CHIP
run gpioget -c $CHIP 0 1 2 3
run "echo 0xa > $DBG/gpio_in"
run gpioget -c $CHIP 0 1 2 3
run gpioset -c $CHIP -t 0 0=1
run "grep -E '^[123]:' $RM/registers"

sec "LED cell"
L=/sys/class/leds/vmfd:green:status
run cat $L/max_brightness $L/brightness
run "echo 128 > $L/brightness"
run "grep '^4:' $RM/registers"
check "LED register is 0x80" 'grep -q "^4: 80" $RM/registers'

sec "hwmon cell with alarm interrupt"
for h in /sys/class/hwmon/*; do [ "$(cat $h/name)" = vmfd ] && HW=$h; done
run grep . $HW/name $HW/temp1_input $HW/temp1_max $HW/temp1_max_alarm
run "echo 40000 > $HW/temp1_max"
run "echo 35 > $DBG/temp"
run cat $HW/temp1_input $HW/temp1_max_alarm
run "echo 45 > $DBG/temp"
run cat $HW/temp1_input $HW/temp1_max_alarm
check "alarm cleared on read" '[ "$(cat $HW/temp1_max_alarm)" = 0 ]'
run "grep -E 'vmfd' /proc/interrupts"

if [ -f $D/vmfd_extcon.ko ]; then
	sec "extcon cell: USB cable detection"
	for e in /sys/class/extcon/*; do
		case $(cat $e/name) in vmfd-extcon*) EX=$e ;; esac
	done
	run grep . $EX/name $EX/state $EX/cable.0/name $EX/cable.0/state
	echo "\$ udevadm monitor --kernel --property --subsystem-match=extcon &"
	udevadm monitor --kernel --property --subsystem-match=extcon \
		> /tmp/extcon.txt 2>&1 &
	mon=$!
	sleep 0.5
	run "echo 1 > $DBG/vbus"
	run cat $EX/state $EX/cable.0/state
	check "USB attached" '[ "$(cat $EX/cable.0/state)" = 1 ]'
	run "echo 0 > $DBG/vbus"
	run cat $EX/state
	sleep 0.3
	kill $mon
	run "grep -E '^(KERNEL|ACTION|STATE|NAME)' /tmp/extcon.txt"
fi

sec "unload: board (removes the core and its cells), then the drivers"
run rmmod vmfd_board
check "cells removed" '! ls -d $P/vmfd-* >/dev/null 2>&1'
for m in $MODS; do run rmmod "$m"; done
sdk_end
