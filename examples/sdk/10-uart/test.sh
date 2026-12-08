#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 10-uart: runs inside the lab VM, from /work/examples/sdk.
set -eu
. ./test-lib.sh
D=./10-uart
sdk_begin sdkuart 'sdkuart|ttySDK'

sec "load: two ports, one null-modem cable"
run insmod $D/sdkuart.ko nports=2
wait_for /dev/ttySDK1 || fail "no /dev/ttySDK1"
run "ls -l /dev/ttySDK*"
run "grep sdkuart /proc/tty/drivers"
run "cat /proc/tty/driver/sdkuart"
run "ls /sys/class/tty/ttySDK0/ | paste -sd' '"
run "cat /sys/class/tty/ttySDK0/type /sys/class/tty/ttySDK0/uartclk /sys/devices/platform/sdkuart.0/peer"
run "stty -F /dev/ttySDK0 -a | head -2"

sec "shell: stty + cat on one end, echo on the other"
run "stty -F /dev/ttySDK1 raw -echo 115200; stty -F /dev/ttySDK0 raw -echo 115200"
run "(timeout 1 cat /dev/ttySDK1 > /tmp/rx.txt &) ; sleep 0.2; echo 'hello over the cable' > /dev/ttySDK0; sleep 1; cat /tmp/rx.txt"
check "received" 'grep -q "hello over the cable" /tmp/rx.txt'

sec "termios C program"
run timeout 60 $D/user/sdkuart_test /dev/ttySDK0 /dev/ttySDK1
run "cat /proc/tty/driver/sdkuart"

sec "loopback mode"
run rmmod sdkuart
run insmod $D/sdkuart.ko nports=1 loopback=1
wait_for /dev/ttySDK0
run "stty -F /dev/ttySDK0 raw -echo 115200"
run "(timeout 1 cat /dev/ttySDK0 > /tmp/lb.txt &) ; sleep 0.2; echo loop > /dev/ttySDK0; sleep 1; cat /tmp/lb.txt"
check "looped back" 'grep -q loop /tmp/lb.txt'
run rmmod sdkuart
sdk_end
