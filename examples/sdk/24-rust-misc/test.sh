#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 24-rust-misc: runs inside the lab VM.
set -eu
. ./test-lib.sh
D=./24-rust-misc
sdk_begin sdk_rust_misc 'sdk.rust.misc'

sec "load"
run insmod $D/sdk_rust_misc.ko
wait_for /dev/sdk-rust-misc
run "ls -l /dev/sdk-rust-misc; grep sdk-rust-misc /proc/misc"

sec "shell: one session per open()"
run "echo first > /dev/sdk-rust-misc; cat /dev/sdk-rust-misc; echo '(empty: a new session)'"
run "exec 3<>/dev/sdk-rust-misc; echo kept >&3; cat <&3; echo '(write_iter leaves the position at 0)'; exec 3>&-"

sec "C test program"
run $D/user/sdk_rust_misc_test
run rmmod sdk_rust_misc
check "node removed" '[ ! -e /dev/sdk-rust-misc ]'
sdk_end
