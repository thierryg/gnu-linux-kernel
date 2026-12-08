#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# 41-usb-hid/test.sh - runs in the lab VM from /work/examples/sdk.
# 1. QEMU's USB keyboard and tablet (qemu.opts): hid-generic + hidraw.
# 2. The "SDK macro pad" (1209:0005) created from user space with uhid:
#    the sdkhid driver binds, maps, fixes, talks feature/output reports.
# 3. The same device as a USB gadget (configfs f_hid on dummy_hcd): the
#    same driver, through usbhid.
set -eu
. ./test-lib.sh
. ./40-usb-bulk/bench/usb-lib.sh
D=./41-usb-hid
sdk_begin sdkhid 'sdkhid|hid-generic|uhid|input:|hidraw|usbhid|SDK macro'

# hid_dev VID PID: sysfs directory of the HID device (empty if none)
hid_dev() { ls -d /sys/bus/hid/devices/*:"$1":"$2".* 2>/dev/null | head -1; }
# hidg BYTE...: write one input report (decimal bytes) to the gadget's /dev/hidg0
hidg() { printf "$(printf '\\%03o' "$@")" > /dev/hidg0; }
# capture N events of the input node of HID device $1 into $2 (background)
capture() {
	ev=$(ls -d "$1"/input/input*/event* | head -1)
	$D/user/sdkhid_events /dev/input/$(basename "$ev") "$2" 3000 > "$3" &
	CAP=$!
	sleep 0.3
}

sec "QEMU USB HID devices on qemu-xhci: bound to hid-generic"
run sh ./40-usb-bulk/bench/usb-tree.sh
run "for h in /sys/bus/hid/devices/*; do echo \$(basename \$h) \
\$(basename \$(readlink \$h/driver)) \
\$(grep HID_NAME \$h/uevent); done"
K=$(hid_dev 0627 0001)
run $D/user/sdkhid_hidraw /dev/$(ls $K/hidraw) info

sec "uhid: the SDK macro pad emulated from user space, driver sdkhid"
run insmod $D/sdkhid.ko
run modprobe uhid
rm -f /tmp/hidcmd; mkfifo /tmp/hidcmd
$D/user/sdkhid_uhid < /tmp/hidcmd > /tmp/uhid.log 2>&1 &
UH=$!
exec 3>/tmp/hidcmd
n=30; while [ -z "$(hid_dev 1209 0005)" ] && [ $n -gt 0 ]; do sleep 0.1; n=$((n-1)); done
H=$(hid_dev 1209 0005)
check "uhid device created" [ -n "$H" ]
sleep 0.3
run basename \$\(readlink $H/driver\)
R=/dev/$(ls $H/hidraw)
run $D/user/sdkhid_hidraw $R info
capture "$H" 7 /tmp/ev1.txt
printf 'buttons 1\nbuttons 0\nbuttons 6\nbuttons 0\n' >&3
printf 'dial 3\ndial -2\nsensor 1234 50000\nsleep 200\n' >&3
wait $CAP || true
run cat /tmp/ev1.txt
run cat $H/sensor
check "sensor parsed by raw_event" grep -q '^1234 50000' $H/sensor

sec "event(): invert the dial; output and feature reports"
run echo 1 \> /sys/module/sdkhid/parameters/invert_dial
capture "$H" 1 /tmp/ev2.txt
printf 'dial 5\nsleep 200\n' >&3
wait $CAP || true
run cat /tmp/ev2.txt
check "dial inverted" grep -q 'REL_DIAL.*-5' /tmp/ev2.txt
run echo 0 \> /sys/module/sdkhid/parameters/invert_dial
run echo 0x05 \> $H/leds
run cat $H/mode
run echo 7 \> $H/mode
run cat $H/mode
run $D/user/sdkhid_hidraw $R setfeature 3 9
run $D/user/sdkhid_hidraw $R getfeature 3
exec 3>&-
wait $UH || true
run cat /tmp/uhid.log
check "device removed" [ -z "$(hid_dev 1209 0005)" ]

sec "USB transport: configfs f_hid gadget with the same report descriptor"
F=$CFS/pad/functions/hid.usb0
run usb_bench_start
run gadget_create pad 0x1209 0x0005 \"SDK macro pad\"
run gadget_function pad hid.usb0
run echo 0 \> $F/protocol
run echo 0 \> $F/subclass
run echo 5 \> $F/report_length
run "$D/user/sdkhid_uhid desc > $F/report_desc"
run "od -An -tx1 $F/report_desc | head -2"
run gadget_link pad hid.usb0
run gadget_bind pad
check "device enumerated" usb_wait 1209 0005
n=30; while [ -z "$(hid_dev 1209 0005)" ] && [ $n -gt 0 ]; do sleep 0.1; n=$((n-1)); done
sleep 0.5
H=$(hid_dev 1209 0005)
run basename $H
run basename \$\(readlink $H/driver\)
run sh ./40-usb-bulk/bench/usb-tree.sh
capture "$H" 4 /tmp/ev3.txt
run hidg 1 2 0
run hidg 1 0 0
run hidg 1 0 253
run hidg 4 1 0 2 0
wait $CAP || true
run cat /tmp/ev3.txt
run cat $H/sensor
(timeout 2 head -c 2 /dev/hidg0 | od -An -tx1 > /tmp/out.txt) &
O=$!
sleep 0.3
run echo 0x0a \> $H/leds
wait $O || true
run "echo gadget received output report: \$(cat /tmp/out.txt)"
try cat $H/mode
run gadget_unbind pad
sleep 0.3
check "hid device gone after unplug" [ -z "$(hid_dev 1209 0005)" ]
run gadget_remove pad
run rmmod sdkhid
sdk_end
