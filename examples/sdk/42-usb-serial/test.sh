#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# 42-usb-serial/test.sh - runs in the lab VM from /work/examples/sdk.
# Bench: configfs gadget with the "gser" function (1209:0002) on dummy_hcd;
# host side sdkserial -> /dev/ttyUSB0, gadget side u_serial -> /dev/ttyGS0.
set -eu
. ./test-lib.sh
. ./40-usb-bulk/bench/usb-lib.sh
D=./42-usb-serial
sdk_begin sdkserial 'sdkserial|ttyUSB|usbserial|ttyGS'

sec "bench: gadget serial function + the host driver"
run usb_bench_start
run gadget_create ser 0x1209 0x0002 \"SDK serial adapter\"
run gadget_function ser gser.0
run cat $CFS/ser/functions/gser.0/port_num
run gadget_link ser gser.0
run modprobe usbserial   # insmod does not load dependencies
run insmod $D/sdkserial.ko dyndbg=+p
run gadget_bind ser
check "device enumerated" usb_wait 1209 0002
check "ttyUSB0 created" wait_for /dev/ttyUSB0
check "ttyGS0 present" wait_for /dev/ttyGS0
run sh ./40-usb-bulk/bench/usb-tree.sh
run ls /sys/bus/usb-serial/drivers/ /sys/bus/usb-serial/devices/
run cat /proc/tty/driver/usbserial

sec "termios: default line settings and a change (stty)"
run stty -F /dev/ttyUSB0 -a \| head -1
# stty reports an error: the driver refused cs7 (set_termios writes back CS8)
expect_fail stty -F /dev/ttyUSB0 9600 cs7 parenb cstopb
run stty -F /dev/ttyUSB0 \| head -1
run "stty -F /dev/ttyUSB0 -a | grep -o 'cs[5-8]'"
check "cs7 refused by the driver (8 data bits only)" \
	"stty -F /dev/ttyUSB0 -a | grep -q cs8"

sec "data: both directions through the gadget (raw mode on both ttys)"
run $D/user/sdkserial_xfer /dev/ttyUSB0 /dev/ttyGS0 100000
run cat /sys/bus/usb-serial/devices/ttyUSB0/sdkserial_stats
run "echo 'hello from the host' > /tmp/msg; stty -F /dev/ttyGS0 raw -echo; \
(timeout 2 head -1 /dev/ttyGS0 > /tmp/rx &); sleep 0.3; \
cat /tmp/msg > /dev/ttyUSB0; sleep 0.5; cat /tmp/rx"

sec "unplug while the tty is open"
exec 4<>/dev/ttyUSB0
run gadget_unbind ser
sleep 0.3
check "ttyUSB0 removed" [ ! -e /dev/ttyUSB0 ]
expect_fail "echo x >&4"
exec 4>&-
run gadget_remove ser
run rmmod sdkserial usbserial
sdk_end
