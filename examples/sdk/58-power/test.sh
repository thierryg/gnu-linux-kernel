#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 58-power: runs inside the lab VM, from /work/examples/sdk.
# Thermal zone + fan (step_wise), battery + adapter (power_supply class),
# regulator provider + consumer (runtime PM, voltage, notifier).
# A template whose framework is disabled in the kernel is not built
# (see the Makefile) and its section is skipped.
set -eu
. ./test-lib.sh
D=./58-power
sdk_begin power 'vreg|vbat|vthermal'
mountpoint -q /sys/kernel/debug || mount -t debugfs none /sys/kernel/debug

# find_class CLASS VALUE FILE: the class device whose FILE contains VALUE
find_class() {
	for d in /sys/class/"$1"/*; do
		[ "$(cat "$d/$3" 2>/dev/null)" = "$2" ] && { echo "$d"; return; }
	done
}

sec "load the drivers, then the board module that declares the devices"
MODS=""
for m in vreg vreg_consumer vbat vthermal; do
	if [ -f $D/$m.ko ]; then
		run insmod $D/$m.ko
		MODS="$m $MODS"
	else
		echo "SKIP $m.ko: framework not enabled in this kernel"
	fi
done
run insmod $D/power_board.ko

if [ -f $D/vthermal.ko ]; then
	sec "thermal zone and cooling device"
	SIM=/sys/bus/platform/devices/vthermal/sim_temp
	wait_for $SIM || fail "vthermal not bound"
	TZ=$(find_class thermal vthermal type)
	CD=$(find_class thermal vfan type)
	echo "zone: $TZ  fan: $CD"
	run grep . $TZ/type $TZ/temp $TZ/mode $TZ/policy
	run grep . $TZ/trip_point_0_type $TZ/trip_point_0_temp \
		$TZ/trip_point_0_hyst $TZ/trip_point_1_type $TZ/trip_point_2_type
	run "ls $TZ | grep cdev"
	run grep . $TZ/cdev0_trip_point $CD/max_state $CD/cur_state
	HW=$(find_class hwmon vthermal name)
	run grep . $HW/name $HW/temp1_input
	# step_wise raises the state by one per rising sample above the trip
	for t in 52000 55000 58000; do
		run "echo $t > $SIM"
		sleep 0.3
		run cat $CD/cur_state
	done
	check "fan at max state" '[ "$(cat $CD/cur_state)" = 3 ]'
	run "echo 85000 > $SIM"
	run "echo 101000 > $SIM"
	run "echo 30000 > $SIM"
	sleep 0.5
	run cat $TZ/temp $CD/cur_state
	check "fan off below trip - hysteresis" '[ "$(cat $CD/cur_state)" = 0 ]'
	run "echo 45000 > $TZ/trip_point_0_temp"
	run "echo 47000 > $SIM"
	sleep 0.5
	run cat $CD/cur_state
	check "writable trip moved" '[ "$(cat $CD/cur_state)" = 1 ]'
	if [ -e $TZ/emul_temp ]; then
		run "echo 20000 > $TZ/emul_temp"
		sleep 0.5
		run cat $TZ/temp $CD/cur_state
		run "echo 0 > $TZ/emul_temp"
		run cat $TZ/temp
	else
		echo "(no emul_temp: CONFIG_THERMAL_EMULATION is off)"
	fi
fi

if [ -f $D/vbat.ko ]; then
	sec "power supply: battery and adapter"
	PS=/sys/class/power_supply
	wait_for $PS/vbat || fail "vbat not registered"
	run ls $PS
	run cat $PS/vbat/uevent
	run grep . $PS/vbat-ac/type $PS/vbat-ac/online
	run "stat -c '%A %n' $PS/vbat/capacity $PS/vbat/status"
	echo "\$ udevadm monitor --kernel --property --subsystem-match=power_supply &"
	udevadm monitor --kernel --property --subsystem-match=power_supply \
		> /tmp/uevents.txt 2>&1 &
	mon=$!
	sleep 0.5
	run "echo 0 > $PS/vbat-ac/online"
	sleep 0.3
	run grep . $PS/vbat/status $PS/vbat/current_now
	check "discharging" '[ "$(cat $PS/vbat/status)" = Discharging ]'
	run "echo 1 > $PS/vbat-ac/online"
	run "echo 100 > $PS/vbat/capacity"
	run "echo 600 > $PS/vbat/temp"
	sleep 0.3
	run grep . $PS/vbat/status $PS/vbat/capacity_level $PS/vbat/health
	check "full" '[ "$(cat $PS/vbat/status)" = Full ]'
	expect_fail "/bin/echo 150 > $PS/vbat/capacity"
	kill $mon
	echo "--- uevents received (first one in full, then one line each):"
	awk '/^KERNEL\[/ { n++ } n == 1' /tmp/uevents.txt
	grep '^KERNEL\[' /tmp/uevents.txt
fi

if [ -f $D/vreg.ko ]; then
	sec "regulator provider and consumer"
	C=/sys/bus/platform/devices/vreg-consumer
	wait_for $C/busy || fail "vreg-consumer not bound"
	RG=$(find_class regulator vreg-ldo1 name)
	run grep . $RG/name $RG/type $RG/state $RG/microvolts \
		$RG/min_microvolts $RG/max_microvolts $RG/num_users
	run grep . $C/microvolts $C/busy $C/power/runtime_status
	run "echo 1 > $C/busy"
	run grep . $RG/state $RG/num_users $C/power/runtime_status
	check "regulator on while busy" '[ "$(cat $RG/state)" = enabled ]'
	run "echo 1800000 > $C/microvolts"
	run grep . $RG/microvolts $C/microvolts
	run "echo 2500000 > $C/microvolts"
	run cat $RG/microvolts
	expect_fail "/bin/echo 5000000 > $C/microvolts"
	run "echo oc > /sys/kernel/debug/vreg/fault"
	run "echo 0 > $C/busy"
	sleep 0.2
	run grep . $RG/state $C/power/runtime_status $C/events
	check "regulator off when idle" '[ "$(cat $RG/state)" = disabled ]'
	run "grep -E 'regulator|vreg' /sys/kernel/debug/regulator/regulator_summary"
fi

sec "unload"
run rmmod power_board
for m in $MODS; do run rmmod "$m"; done
sdk_end
