#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 52-iio: runs inside the lab VM, from /work/examples/sdk.
# Direct mode (raw/scale/offset/sampling_frequency), then a triggered
# buffer driven by an hrtimer software trigger created through configfs,
# read from /dev/iio:deviceN by iio_read; runtime PM around both.
set -eu
. ./test-lib.sh
D=./52-iio
sdk_begin viio 'viio|iio'
PM=/sys/bus/platform/devices/viio/power

sec "load and look at the IIO sysfs ABI"
try modprobe industrialio
try modprobe industrialio-triggered-buffer
run insmod $D/viio.ko
I=/sys/bus/iio/devices/$(basename "$(ls -d /sys/bus/platform/devices/viio/iio:device*)")
DEV=/dev/$(basename "$I")
run "ls $I $I/scan_elements"
run "(cd $I && grep . name in_accel_x_raw in_accel_y_raw in_accel_z_raw in_accel_scale)"
run "(cd $I && grep . in_temp_raw in_temp_offset in_temp_scale)"
run "(cd $I && grep . sampling_frequency sampling_frequency_available)"
run "echo 50 > $I/sampling_frequency"
run cat $I/sampling_frequency
expect_fail "echo 33 > $I/sampling_frequency"

sec "runtime PM around a raw read (autosuspend 200 ms)"
sleep 0.5
run cat $PM/runtime_status
run cat $I/in_accel_x_raw $PM/runtime_status

sec "an hrtimer trigger, created through configfs"
mountpoint -q /sys/kernel/config || mount -t configfs none /sys/kernel/config
try modprobe iio-trig-hrtimer
run mkdir /sys/kernel/config/iio/triggers/hrtimer/viio-t0
T=
for t in /sys/bus/iio/devices/trigger*; do
	[ "$(cat "$t/name")" = viio-t0 ] && T=$t
done
run "ls $T"
run "echo 100 > $T/sampling_frequency"
run "echo viio-t0 > $I/trigger/current_trigger"
run cat $I/trigger/current_trigger

sec "triggered buffer: x, y, temp and timestamp"
run "echo 1 > $I/scan_elements/in_accel_x_en"
run "echo 1 > $I/scan_elements/in_accel_y_en"
run "echo 1 > $I/scan_elements/in_temp_en"
run "echo 1 > $I/scan_elements/in_timestamp_en"
run "echo 64 > $I/buffer0/length"
run "echo 1 > $I/buffer0/enable"
run cat $PM/runtime_status
check "powered while buffering" '[ "$(cat $PM/runtime_status)" = active ]'
expect_fail "cat $I/in_accel_x_raw"
expect_fail "echo 10 > $I/sampling_frequency"
run "$D/user/iio_read $I 5"
run cat $I/buffer0/data_available
run "echo 0 > $I/buffer0/enable"
sleep 0.5
run cat $PM/runtime_status
check "suspended after the buffer is off" '[ "$(cat $PM/runtime_status)" = suspended ]'

sec "unload"
run "echo > $I/trigger/current_trigger"
# No rmdir of the trigger: in 7.3.8 trigger_drop_group()
# (drivers/iio/industrialio-sw-trigger.c) frees the trigger, then configfs
# calls config_item_put() on it: a use-after-free that KASAN reports. The
# trigger stays in configfs; it is independent of viio, which unloads.
run ls /sys/kernel/config/iio/triggers/hrtimer
run rmmod viio
check "device gone" '[ ! -e $I ]'
sdk_end
