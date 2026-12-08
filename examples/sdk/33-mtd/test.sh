#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 33-mtd: runs inside the lab VM.
set -eu
. ./test-lib.sh
D=./33-mtd
sdk_begin sdkmtd 'sdkmtd|mtd|ubi'

sec "load: a 1 MiB NOR flash with two partitions"
run modprobe mtd
run insmod $D/sdkmtd.ko
wait_for /dev/mtd1 || fail "no /dev/mtd1"
run cat /proc/mtd
run "mtdinfo /dev/mtd1"
run "cat /sys/class/mtd/mtd0/flags /sys/class/mtd/mtd1/erasesize"

sec "NOR semantics through /dev/mtd1 (C, mtd-abi ioctls)"
run $D/user/mtd_nor_test /dev/mtd1
expect_fail "flash_erase /dev/mtd0 0 1"

sec "mtd-utils: erase, write, read back"
run "flash_erase /dev/mtd1 0 0"
run "head -c 100000 /dev/urandom > /tmp/img; mtd_debug write /dev/mtd1 0 100000 /tmp/img"
run "mtd_debug read /dev/mtd1 0 100000 /tmp/back"
check "read back = written" 'cmp /tmp/img /tmp/back'
run "cat /sys/devices/faux/sdkmtd/erase_cycles"

sec "mtdblock: the flash as a (read-mostly) block device"
run modprobe mtdblock
wait_for /dev/mtdblock1
run "cmp -n 100000 /tmp/img /dev/mtdblock1 && echo identical"

sec "UBI on the data partition: attach, volume, write, read"
run modprobe ubi
run "flash_erase /dev/mtd1 0 0 >/dev/null"
run "ubiattach -p /dev/mtd1"
wait_for /dev/ubi0
run "ubinfo /dev/ubi0 | sed -n '1,12p'"
run "ubimkvol /dev/ubi0 -N config -s 128KiB"
run "printf 'key=value\\n' > /tmp/vol; ubiupdatevol /dev/ubi0_0 /tmp/vol; head -c 10 /dev/ubi0_0"
run "cat /sys/devices/faux/sdkmtd/erase_cycles"
run "ubidetach -p /dev/mtd1"

sec "unload"
run rmmod ubi mtdblock
run rmmod sdkmtd
sdk_end
