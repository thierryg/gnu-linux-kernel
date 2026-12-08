#!/bin/sh
# printk-levels.sh - the console log level, /dev/kmsg, dmesg filters and the
# printk sysctls, on a running kernel (run as root, in the lab VM).
# SPDX-License-Identifier: BSD-3-Clause
set -eu
D=$(dirname "$0")/..
run() { echo "\$ $*"; "$@"; }
w() { echo "\$ $*"; sh -c "$*"; }

# console_loglevel default_message_loglevel minimum_console_loglevel
# default_console_loglevel
run cat /proc/sys/kernel/printk
run cat /proc/sys/kernel/printk_ratelimit /proc/sys/kernel/printk_ratelimit_burst
run cat /proc/sys/kernel/printk_devkmsg
dmesg -C

# user space can write into the kernel log: "<N>" selects the level
for lvl in 0 1 2 3 4 5 6 7; do
	printf '<%d>kmsg-demo: written at level %d from user space\n' "$lvl" "$lvl" \
		> /dev/kmsg
done
echo '$ dmesg --level=err,warn       # only levels 3 and 4'
dmesg --level=err,warn
echo '$ dmesg -x | tail -4            # -x: facility and level decoded'
dmesg -x | tail -4
echo '$ dmesg -r | tail -2            # raw: <prio> = facility*8 + level'
dmesg -r | tail -2

# The kernel module: every pr_*() level and helper
insmod "$D/printk_demo/printk_demo.ko"
rmmod printk_demo
echo '$ dmesg | grep -E "printk_demo|misc printk_demo"'
dmesg | grep -E "printk_demo"
echo '$ dmesg --level=debug | grep printk_demo   # pr_debug is off: nothing'
dmesg --level=debug | grep printk_demo || echo "(none)"

# Console level 8: every message also goes to the console (here ttyS0)
w 'echo 8 > /proc/sys/kernel/printk'
run cat /proc/sys/kernel/printk
w 'echo "4 4 1 7" > /proc/sys/kernel/printk'
# The same through dmesg -n (klogctl(SYSLOG_ACTION_CONSOLE_LEVEL))
run dmesg -n 1
run cat /proc/sys/kernel/printk

# Human-readable timestamps (-T: wall clock, can drift after suspend)
echo '$ dmesg -T | tail -1'
dmesg -T | tail -1
# /proc/kmsg is the old, destructive read interface (one reader only);
# /dev/kmsg (3.5+) gives one record per read with sequence numbers
echo '$ head -c 200 /dev/kmsg    (prio,seq,timestamp_us,flags;text)'
dd if=/dev/kmsg bs=1024 count=1 2>/dev/null | head -c 200; echo
