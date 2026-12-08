#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 11-serdev: runs inside the lab VM.
set -eu
. ./test-lib.sh
D=./11-serdev
sdk_begin sdkserdev 'sdkserdev|sdkuart|sdk-uart|serial'

sec "the UART driver with one ordinary port (ttySDK0, line 0)"
run insmod ./10-uart/sdkuart.ko nports=1
run "ls /dev/ttySDK*"

sec "describe line 1 in the device tree, with a sensor node under it"
run insmod $D/sdkserdev.ko
run insmod $D/sdkserdev_dt.ko
wait_for /sys/bus/serial/devices/serial0-0/driver || fail "serdev device not bound"
run "find /sys/firmware/devicetree/base/sdk-uart@1 | sort"
run "cat /sys/firmware/devicetree/base/sdk-uart@1/sensor/compatible; echo"
run "ls /sys/bus/serial/devices/"
run "readlink /sys/bus/serial/devices/serial0-0/driver"
run "ls /dev/ttySDK*"
check "line 1 has no tty node (owned by serdev)" '[ ! -e /dev/ttySDK1 ]'
run "cat /sys/bus/serial/devices/serial0-0/modalias; echo"

sec "the sensor simulator on ttySDK0, queries from sysfs"
Q=/sys/bus/serial/devices/serial0-0/query
$D/user/serdev_sim /dev/ttySDK0 4 2>/tmp/sim.log &
sleep 0.5
run "echo 'ID?' > $Q; cat $Q"
check "ID reply" 'grep -q "SDKSENSOR 1.0" $Q'
run "echo 'T?' > $Q; cat $Q; echo 'T?' > $Q; cat $Q"
run "echo 'BAD' > $Q; cat $Q"
run cat /sys/bus/serial/devices/serial0-0/stats
wait
run cat /tmp/sim.log
expect_fail "/bin/echo 'T?' > $Q"

sec "unload"
run rmmod sdkserdev_dt
run rmmod sdkserdev
run rmmod sdkuart
check "nodes removed" '[ ! -e /sys/firmware/devicetree/base/sdk-uart@1 ]'
sdk_end
