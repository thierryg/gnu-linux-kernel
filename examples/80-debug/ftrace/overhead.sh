#!/bin/sh
# overhead.sh - cost of ftrace on a syscall-heavy workload (perf bench
# syscall basic: getppid() in a loop): nop, one filtered function,
# every function, function_graph, and a trace event.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
D=$(cd "$(dirname "$0")/.." && pwd)
. "$D/ftrace/lib.sh"
reset_ftrace
bench() {
	perf bench syscall basic -l 1000000 2>/dev/null | \
		awk '/usecs\/op/ { printf "%-38s %s usecs/op\n", "'"$1"'", $1 }'
}
bench "nop (ftrace compiled in, idle)"
echo do_sys_openat2 > $T/set_ftrace_filter; echo function > $T/current_tracer
bench "function, 1 unrelated function"
echo __do_sys_getppid > $T/set_ftrace_filter
bench "function, filter = __do_sys_getppid"
echo > $T/set_ftrace_filter
bench "function, ALL functions"
echo nop > $T/current_tracer
echo function_graph > $T/current_tracer
bench "function_graph, ALL functions"
reset_ftrace
echo 1 > $T/events/raw_syscalls/enable
bench "event raw_syscalls (enter+exit)"
reset_ftrace
echo 0 > $T/events/raw_syscalls/enable
run cat $T/dyn_ftrace_total_info
