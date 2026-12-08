#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 00-template-platform: runs inside the lab VM, from /work/examples/sdk.
set -eu
. ./test-lib.sh
D=./00-template-platform
sdk_begin sdkplat
S=/sys/bus/platform/devices/sdkplat.0

sec "load the driver, then the board that declares the device"
run "modinfo -F alias $D/sdkplat.ko"
run insmod $D/sdkplat.ko 'dyndbg=+p'
run insmod $D/sdkplat_board.ko
wait_for $S/driver || fail "device not bound"
run "readlink $S/driver"
run "ls $S"
run "cat $S/modalias $S/uevent"
run "cat /proc/interrupts | grep -E 'CPU|sdkplat'"

sec "firmware properties (software node) and sysfs attributes"
run cat $S/label $S/period_ms
check "label from the software node" '[ "$(cat $S/label)" = board-sampler ]'
check "period-ms from the software node" '[ "$(cat $S/period_ms)" = 5 ]'
run "for i in 1 2 3; do cat $S/sample; done"
run cat $S/irq_count
check "interrupts were handled" '[ "$(cat $S/irq_count)" -ge 3 ]'
expect_fail "/bin/echo 0 > $S/period_ms"
run "echo 50 > $S/period_ms"
run "cat $S/sample; cat $S/sample"

sec "runtime PM: autosuspend after 200 ms, cache-only writes, resume"
run cat $S/power/runtime_status $S/power/autosuspend_delay_ms
sleep 0.5
run cat $S/power/runtime_status
check "suspended after the autosuspend delay" '[ "$(cat $S/power/runtime_status)" = suspended ]'
run "echo 7 > $S/period_ms"
run "cat /sys/kernel/debug/regmap/sdkplat.0/registers"
run cat $S/sample $S/power/runtime_status
run "cat /sys/kernel/debug/sdkplat.0/state"
run "cat $S/power/runtime_active_time $S/power/runtime_suspended_time >/dev/null"

sec "system sleep callbacks (wired to the runtime PM ones)"
run "cat /sys/power/state /sys/power/mem_sleep"
# The suspend itself is not run: freezing tasks hangs the virtme-ng guest,
# whose root file system is 9p. On real hardware: rtcwake -m mem -s 5.

sec "unbind / bind by hand, then unload"
run "echo sdkplat.0 > /sys/bus/platform/drivers/sdkplat/unbind"
check "unbound" '[ ! -e $S/driver ]'
run "echo sdkplat.0 > /sys/bus/platform/drivers/sdkplat/bind"
wait_for $S/driver
run cat $S/sample
run rmmod sdkplat_board
run rmmod sdkplat
check "no device left" '[ ! -e $S ]'
sdk_end
