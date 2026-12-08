#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# 40-usb-bulk/test.sh - runs in the lab VM from /work/examples/sdk.
# Bench: configfs gadget "loopback" (1209:0001) on dummy_hcd; host driver sdkbulk.
set -eu
. ./test-lib.sh
. ./40-usb-bulk/bench/usb-lib.sh
D=./40-usb-bulk
sdk_begin sdkbulk 'sdkbulk|usbtest|dummy_hcd|usb 1-1|zero'

sec "test bench: dummy_hcd + configfs loopback gadget"
run usb_bench_start
run ls /sys/class/udc
run gadget_create loop 0x1209 0x0001 \"SDK bulk loopback\"
# usb_f_ss_lb provides Loopback and SourceSink (no autoload alias for Loopback)
run modprobe usb_f_ss_lb
run gadget_function loop Loopback.0
run cat $CFS/loop/functions/Loopback.0/qlen $CFS/loop/functions/Loopback.0/bulk_buflen
run gadget_link loop Loopback.0
run insmod $D/sdkbulk.ko
run gadget_bind loop
check "device enumerated" usb_wait 1209 0001
U=$(usb_find 1209 0001 || echo none)
check "sdkbulk bound" wait_for /dev/sdkbulk0
run sh $D/bench/usb-tree.sh
run "lsusb -d 1209:0001 -v | grep -E 'idVendor|idProduct|bInterfaceClass|\
bEndpointAddress|wMaxPacketSize|Transfer Type'"
run ls -l /dev/sdkbulk0
run cat /sys/bus/usb/drivers/sdkbulk/$U:1.0/modalias

sec "data path: sizes around wMaxPacketSize, then a pipelined transfer"
run $D/user/sdkbulk_loop /dev/sdkbulk0 sizes
run $D/user/sdkbulk_loop /dev/sdkbulk0 bench 8
run cat /sys/bus/usb/devices/$U:1.0/sdkbulk_stats

sec "usbmon: the URBs of one 513-byte loop (bus 1, text API)"
run usbmon_start "$(cat /sys/bus/usb/devices/$U/busnum)"
run "printf '%513s' x > /dev/sdkbulk0 && head -c 513 /dev/sdkbulk0 | wc -c"
run usbmon_stop 12
run sh $D/bench/urb-errors.sh \< /tmp/usbmon.txt

sec "read timeout (nothing to receive) and module parameters"
run echo 300 \> /sys/module/sdkbulk/parameters/rx_timeout_ms
run $D/user/sdkbulk_loop /dev/sdkbulk0 timeout
run grep . /sys/module/sdkbulk/parameters/*

sec "runtime PM: autosuspend while the node is closed"
run echo 100 \> /sys/bus/usb/devices/$U/power/autosuspend_delay_ms
run echo auto \> /sys/bus/usb/devices/$U/power/control
sleep 1
run cat /sys/bus/usb/devices/$U/power/runtime_status
check "device autosuspended" \
	[ "$(cat /sys/bus/usb/devices/$U/power/runtime_status)" = suspended ]
run "$D/user/sdkbulk_loop /dev/sdkbulk0 sizes > /dev/null && echo loop ok after resume"
run cat /sys/bus/usb/devices/$U/power/runtime_status
run echo on \> /sys/bus/usb/devices/$U/power/control

sec "reset: pre_reset/post_reset quiesce the driver"
run usbreset 1209:0001
try head -c 1 /dev/sdkbulk0
run "$D/user/sdkbulk_loop /dev/sdkbulk0 sizes > /dev/null && echo loop ok after reset"

sec "disconnect while a reader is blocked in read()"
run echo 0 \> /sys/module/sdkbulk/parameters/rx_timeout_ms
$D/user/sdkbulk_loop /dev/sdkbulk0 hold > /tmp/hold.txt 2>&1 &
HOLD=$!
sleep 0.5
run gadget_unbind loop
wait $HOLD || true
run cat /tmp/hold.txt
check "reader failed, writer got ENODEV" \
	"grep -q 'read() = -1' /tmp/hold.txt && \
grep -q 'write() = -1 (No such device)' /tmp/hold.txt"
check "node removed" [ ! -e /dev/sdkbulk0 ]

sec "comparison: the in-tree usbtest driver + testusb on gadget zero (sourcesink)"
run gadget_create zero 0x0525 0xa4a0 \"Gadget Zero\"
run gadget_function zero SourceSink.0
run gadget_link zero SourceSink.0
run gadget_remove loop
run modprobe usbtest
run gadget_bind zero
check "gadget zero enumerated" usb_wait 0525 a4a0
sleep 0.5
run "$D/user/testusb -a -t 1 -c 200 -s 4096 2>&1 | sed 's/[0-9.]* secs/N secs/'"
run "$D/user/testusb -a -t 2 -c 200 -s 4096 2>&1 | sed 's/[0-9.]* secs/N secs/'"
run "$D/user/testusb -a -t 9 -c 20 2>&1 | sed 's/[0-9.]* secs/N secs/'"
run "$D/user/testusb -a -t 10 -c 20 2>&1 | sed 's/[0-9.]* secs/N secs/'"
run gadget_remove zero
run rmmod usbtest
run rmmod sdkbulk
sdk_end
