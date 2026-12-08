#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 54-watchdog: runs inside the lab VM, from /work/examples/sdk.
# Loads vwdt, reads its sysfs class attributes, then drives it with the
# WDIOC_* ioctls (wdt_test): pings, magic close, expiry with pretimeout,
# unexpected close, and the reset cause reported after a rebind.
set -eu
. ./test-lib.sh
D=./54-watchdog
sdk_begin vwdt 'vwdt|watchdog'

sec "load the driver (it instantiates its own platform device)"
run "modinfo -F parm $D/vwdt.ko"
run insmod $D/vwdt.ko
WD=$(ls /sys/bus/platform/devices/vwdt/watchdog/)
DEV=/dev/$WD
S=/sys/class/watchdog/$WD
echo "device: $DEV"
run "ls $S"
run "grep . $S/identity $S/state $S/timeout $S/pretimeout $S/nowayout \
$S/bootstatus $S/status"
try "grep . $S/pretimeout_governor $S/pretimeout_available_governors"
run wdctl $DEV

sec "info through the ioctls (open starts it, magic close stops it)"
run $D/user/wdt_test info $DEV
run cat $S/state
check "stopped by magic close" '[ "$(cat $S/state)" = inactive ]'

sec "keepalive pings"
run $D/user/wdt_test ping $DEV 3
run cat $S/state $S/pings

sec "no ping: pretimeout after 1 s, expiry after 2 s"
run $D/user/wdt_test expire $DEV
run cat $S/expirations
check "expired once" '[ "$(cat $S/expirations)" = 1 ]'

sec "unexpected close (no 'V'): the core warns and leaves it running"
run $D/user/wdt_test noclose $DEV
run cat $S/state $S/timeleft
check "still active" '[ "$(cat $S/state)" = active ]'
# A restarted daemon takes over: open + magic close stops it. This also
# drops the module reference the core keeps while the hardware runs
# unattended (otherwise rmmod fails with "in use").
run $D/user/wdt_test info $DEV
run cat $S/state

sec "rebind: the new instance reports the reset cause (WDIOF_CARDRESET)"
run "echo vwdt > /sys/bus/platform/drivers/vwdt/unbind"
run "echo vwdt > /sys/bus/platform/drivers/vwdt/bind"
WD=$(ls /sys/bus/platform/devices/vwdt/watchdog/)
run cat /sys/class/watchdog/$WD/bootstatus
check "bootstatus is CARDRESET (0x20)" \
	'[ "$(cat /sys/class/watchdog/$WD/bootstatus)" = 32 ]'

sec "unload"
run rmmod vwdt
sdk_end
