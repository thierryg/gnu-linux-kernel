#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 01-template-misc: runs inside the lab VM, from /work/examples/sdk.
set -eu
. ./test-lib.sh
D=./01-template-misc
sdk_begin sdkmisc

sec "load"
run insmod $D/sdkmisc.ko fifo_size=4000
wait_for /dev/sdkmisc
run "ls -l /dev/sdkmisc"
run "cat /sys/class/misc/sdkmisc/dev /sys/class/misc/sdkmisc/uevent"
run "grep sdkmisc /proc/misc"
run cat /sys/module/sdkmisc/parameters/fifo_size

sec "shell access"
run "echo 'from the shell' > /dev/sdkmisc"
run cat /sys/class/misc/sdkmisc/used
run "timeout 1 dd if=/dev/sdkmisc bs=64 count=1 iflag=nonblock status=none"

sec "C test program"
run $D/user/sdkmisc_test

sec "the module is pinned while a file is open"
exec 3<>/dev/sdkmisc
expect_fail rmmod sdkmisc
exec 3>&-
run rmmod sdkmisc
check "node removed" '[ ! -e /dev/sdkmisc ]'
sdk_end
