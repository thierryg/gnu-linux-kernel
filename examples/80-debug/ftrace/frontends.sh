#!/bin/sh
# frontends.sh - ftrace without echo: trace-cmd (libtracefs), perf ftrace,
# and ftrace from a module (struct ftrace_ops).
# SPDX-License-Identifier: BSD-3-Clause
set -eu
D=$(cd "$(dirname "$0")/.." && pwd)
. "$D/ftrace/lib.sh"
reset_ftrace
cd /tmp

echo "== trace-cmd list / record / report / stat"
w 'trace-cmd list -t'
w 'trace-cmd list -e "sched:sched_wak*"'
run trace-cmd record -q -e sched:sched_process_exec \
	-e syscalls:sys_enter_openat -f 'flags == 0' -F cat /etc/hostname
echo "\$ trace-cmd report | head -8"
trace-cmd report 2>/dev/null | head -8
run trace-cmd record -q -p function_graph -g do_sys_openat2 \
	--max-graph-depth 2 -F cat /etc/hostname
echo "\$ trace-cmd report --cpu 0,1 | grep -v '^cpus=' | head -12"
trace-cmd report 2>/dev/null | grep -v '^cpus=' | head -12
echo "\$ ls -l trace.dat"; ls -l trace.dat | awk '{print $5, $9}'
run trace-cmd stat
run trace-cmd reset

# trace-cmd stream (live output, no file) and trace-cmd profile (per-task
# wake-up/block/run statistics) are interactive: stop them with Ctrl-C.

echo "== perf ftrace: the function_graph tracer through perf"
run perf ftrace -G do_sys_openat2 --graph-opts depth=2 -- cat /etc/hostname
echo "\$ perf ftrace latency -T vfs_read -- dd if=/dev/zero of=/dev/null bs=4k count=2000"
perf ftrace latency -T vfs_read -- dd if=/dev/zero of=/dev/null bs=4k count=2000 2>&1 \
	| grep -v records || true
reset_ftrace

echo "== ftrace from a module: struct ftrace_ops on vfs_read/vfs_write"
run insmod "$D/ftrace_ops_demo/ftrace_ops_demo.ko"
w 'grep -E "vfs_(read|write)" /sys/kernel/tracing/enabled_functions'
run dd if=/dev/zero of=/dev/null bs=4k count=1000 status=none
run cat /sys/kernel/debug/ftrace_ops_demo
run rmmod ftrace_ops_demo
