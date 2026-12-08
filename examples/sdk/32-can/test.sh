#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 32-can: runs inside the lab VM.
set -eu
. ./test-lib.sh
D=./32-can
sdk_begin sdkcan 'sdkcan|can:'

sec "load: two CAN interfaces on one bus"
run "modinfo -F depends $D/sdkcan.ko"
run modprobe can-dev
run modprobe can-raw
run insmod $D/sdkcan.ko ndevs=2
run "ip -br link show type can"
expect_fail "ip link set sdkcan0 up"
run "ip link set sdkcan0 type can bitrate 500000"
run "ip link set sdkcan1 type can bitrate 500000 berr-reporting on"
run "ip link set sdkcan0 up; ip link set sdkcan1 up"
run "ip -details link show sdkcan0 | sed -n '1,8p'"

sec "can-utils: cansend / candump"
run "(timeout 1 candump -L sdkcan1 > /tmp/dump.txt &); sleep 0.2; cansend sdkcan0 123#DEADBEEF; cansend sdkcan0 7FF#R; cansend sdkcan0 456#11.22.33; sleep 0.9; sed 's/^([0-9.]*)/(T)/' /tmp/dump.txt"
check "3 frames" '[ "$(wc -l < /tmp/dump.txt)" = 3 ]'

sec "SocketCAN in C"
run $D/user/can_test sdkcan0 sdkcan1
run "ip -s link show sdkcan1 | sed -n '3,6p'"

sec "timing: 1000 frames of 8 bytes at 125 kbit/s and at 1 Mbit/s (111 bits each)"
for br in 125000 1000000; do
	run "ip link set sdkcan0 down; ip link set sdkcan0 type can bitrate $br; ip link set sdkcan0 up"
	run $D/user/can_test --burst sdkcan0 1000
done

sec "no receiver: ACK errors, error-passive, bus-off, restart"
run "ip link set sdkcan1 down"
run "(timeout 2 candump -n 3 sdkcan0,0:0,#FFFFFFFF > /tmp/err.txt &); sleep 0.2; for i in \$(seq 40); do cansend sdkcan0 001#01 2>/dev/null; sleep 0.01; done; sleep 0.5; sed 's/^ *//' /tmp/err.txt | head -12"
run "ip -details link show sdkcan0 | grep -E 'state|berr'"
check "bus-off" 'ip -details link show sdkcan0 | grep -q BUS-OFF'
run "ip link set sdkcan0 type can restart"
run "ip -details link show sdkcan0 | grep -E 'state|berr'"
run "ip -details -s link show sdkcan0 | grep -A1 -E 're-started'"

sec "unload"
run "ip link set sdkcan0 down"
run rmmod sdkcan
sdk_end
