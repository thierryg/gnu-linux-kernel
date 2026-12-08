#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 62-firmware: runs inside the lab VM, from /work/examples/sdk.
# Firmware loading (async at probe, on demand, optional file, bad images),
# firmware upload to the device flash, device properties from a software
# node and from a device-tree overlay applied at run time.
set -eu
. ./test-lib.sh
D=./62-firmware
sdk_begin firmware 'vfw|vprop|firmware|OF:'
FWDIR=$(pwd)/62-firmware/fw
FW=$FWDIR/example
S=/sys/bus/platform/devices/vfw

sec "firmware search path and files"
# The root file system of the VM is read-only: point the loader at ./fw
# (same as booting with firmware_class.path=...).
run "printf %s $FWDIR > /sys/module/firmware_class/parameters/path"
run cat /sys/module/firmware_class/parameters/path
run "ls -l $FW | sed 1d"
run "modinfo -F firmware $D/vfw.ko"

sec "asynchronous load at probe time"
run insmod $D/vfw.ko
run insmod $D/vprop.ko
run insmod $D/fw_board.ko
wait_for $S/fw_state || fail "vfw not bound"
n=50
while [ "$(cat $S/fw_state)" = waiting ] && [ $n -gt 0 ]; do
	sleep 0.1; n=$((n - 1))
done
run cat $S/fw_state $S/fw_version
check "image 1.2 running" '[ "$(cat $S/fw_version)" = 1.2 ]'

sec "on-demand load, bad images, missing file"
run "$D/user/mkvfw $FW/vfw-1.3.bin 1 3 8192"
run "echo example/vfw-1.3.bin > $S/load"
run cat $S/fw_version
check "image 1.3 running" '[ "$(cat $S/fw_version)" = 1.3 ]'
run "$D/user/mkvfw $FW/vfw-bad.bin 2 0 1024 corrupt"
expect_fail "/bin/echo example/vfw-bad.bin > $S/load"
run cat $S/fw_state
expect_fail "/bin/echo example/missing.bin > $S/load"
expect_fail "/bin/echo ../../etc/passwd > $S/load"

sec "optional calibration file: absent, then present (rebind)"
run "dmesg | grep -E 'calibration'"
run "head -c 8 /dev/zero > $FW/vfw-calib.bin"
run "echo vfw > /sys/bus/platform/drivers/vfw/unbind"
run "echo vfw > /sys/bus/platform/drivers/vfw/bind"
sleep 0.5
run "dmesg | grep -E 'calibration'"

UP=/sys/class/firmware/vfw-flash
if [ -d $UP ]; then
	sec "firmware upload into the device flash"
	run "ls $UP"
	run cat $UP/status $UP/error
	upload() {
		echo 1 > $UP/loading
		cat "$1" > $UP/data
		echo 0 > $UP/loading
		n=50
		while [ "$(cat $UP/status)" != idle ] && [ $n -gt 0 ]; do
			sleep 0.1; n=$((n - 1))
		done
	}
	run "$D/user/mkvfw /tmp/flash-2.0.bin 2 0 20000"
	run "upload /tmp/flash-2.0.bin"
	run cat $UP/status $UP/error $UP/remaining_size
	check "upload succeeded" '[ -z "$(cat $UP/error)" ]'
	run "upload $FW/vfw-bad.bin"
	run cat $UP/status $UP/error
	check "bad image refused" '[ "$(cat $UP/error)" = preparing:firmware-invalid ]'
else
	echo "(no $UP: CONFIG_FW_UPLOAD is off in this kernel)"
fi

sec "device properties from a software node"
P=/sys/bus/platform/devices/vprop.0
wait_for $P/summary || fail "vprop.0 not bound"
run cat $P/summary $P/fwnode

if [ -f $D/vprop_overlay.ko ]; then
	sec "device properties from a device-tree overlay"
	run "ls /sys/firmware/devicetree/base"
	run "insmod $D/vprop_overlay.ko"
	run "ls /sys/firmware/devicetree/base"
	run "ls /sys/firmware/devicetree/base/vprop-sensor"
	run "tr -d '\\000' < /sys/firmware/devicetree/base/vprop-sensor/label; echo"
	run "ls /sys/bus/platform/drivers/vprop"
	P2=$(ls -d /sys/bus/platform/drivers/vprop/*vprop-sensor* | head -1)
	run cat $P2/summary $P2/fwnode $P2/modalias
	check "DT device bound" '[ -n "$P2" ] && grep -q dt-sensor $P2/summary'
	run rmmod vprop_overlay
	check "node gone" '[ ! -e /sys/firmware/devicetree/base/vprop-sensor ]'
else
	echo "(vprop_overlay not built: CONFIG_OF_OVERLAY is off in this kernel)"
fi

sec "unload"
run rmmod fw_board
run rmmod vprop
run rmmod vfw
sdk_end
