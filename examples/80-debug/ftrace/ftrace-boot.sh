#!/bin/sh
# ftrace-boot.sh - read what boot-time tracing recorded (run in a VM booted
# with: trace_event=initcall:initcall_finish trace_buf_size=4M
#       ftrace_dump_on_oops ftrace=function ftrace_filter=do_sys_openat2)
# then let an oops dump the trace buffer into the kernel log.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
D=$(cd "$(dirname "$0")/.." && pwd)
. "$D/ftrace/lib.sh"
echo "\$ tr ' ' '\\n' < /proc/cmdline | grep -E 'trace|ftrace'"
tr ' ' '\n' < /proc/cmdline | grep -E 'trace|ftrace'
run cat $T/current_tracer $T/set_ftrace_filter $T/set_event
echo "\$ grep -c initcall_finish $T/trace"
grep -c initcall_finish $T/trace
echo "-- the 6 slowest initcalls of this boot (duration in usecs)"
body | grep initcall_finish | sed 's/.*func=\([^ ]*\) .*duration=\([0-9]*\).*/\2 \1/' \
	| sort -rn | head -6
echo "-- function tracer active since boot (do_sys_openat2 callers)"
body | grep do_sys_openat2 | head -3
run cat /proc/sys/kernel/ftrace_dump_on_oops

echo "== an oops dumps the ftrace buffer to the console (ftrace_dump_on_oops)"
w "echo 0 > $T/events/initcall/enable"
echo > $T/trace
w "echo 'last words before the oops' > $T/trace_marker"
dmesg -C
insmod "$D/oops_demo/oops_demo.ko"
sh -c 'echo null > /sys/kernel/debug/oops_demo/trigger' || echo "writer died ($?)"
dmesg | grep -E 'Dumping ftrace|tracing_mark_write|do_sys_openat2 <-|-------' | head -8
