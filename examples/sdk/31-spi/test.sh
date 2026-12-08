#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 31-spi: runs inside the lab VM.
set -eu
. ./test-lib.sh
D=./31-spi
sdk_begin sdkspi 'sdkspi|spidev'

sec "controller, chips and client driver"
run insmod $D/sdkspi_dev.ko
run insmod $D/sdkspi_ctrl.ko
wait_for /sys/bus/spi/drivers/sdkspi_dev/spi0.0 || fail "client not bound"
run "ls /sys/class/spi_master/ /sys/bus/spi/devices/"
run "cat /sys/bus/spi/devices/spi0.0/modalias /sys/bus/spi/devices/spi0.1/modalias"
run "readlink /sys/bus/spi/devices/spi0.0/driver"

sec "the client driver: regmap over SPI"
S=/sys/bus/spi/devices/spi0.0
run cat $S/who_am_i $S/value
run "echo 3735928559 > $S/value; cat $S/value"
check "32-bit value round trip" '[ "$(cat $S/value)" = 3735928559 ]'
run "cat /sys/kernel/debug/regmap/spi0.0/registers | grep -E '^(0f|10|11|12|13|20):'"
run "grep . /sys/class/spi_master/spi0/statistics/messages /sys/class/spi_master/spi0/statistics/bytes /sys/class/spi_master/spi0/statistics/transfers_split_maxsize"

sec "CS1 from user space: driver_override -> spidev"
run modprobe spidev
run "echo spidev > /sys/bus/spi/devices/spi0.1/driver_override"
run "echo spi0.1 > /sys/bus/spi/drivers/spidev/bind"
wait_for /dev/spidev0.1
run "ls -l /dev/spidev0.1"
run $D/user/spidev_test /dev/spidev0.1
run "echo spi0.1 > /sys/bus/spi/drivers/spidev/unbind"

sec "unload"
run rmmod sdkspi_ctrl
run rmmod sdkspi_dev spidev
sdk_end
