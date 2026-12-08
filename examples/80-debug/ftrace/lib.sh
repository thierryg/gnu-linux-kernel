# lib.sh - helpers shared by the ftrace scripts (sourced, not run).
# SPDX-License-Identifier: BSD-3-Clause
T=/sys/kernel/tracing
run() { echo "\$ $*"; "$@"; }
# show a command that redirects into tracefs, then run it through sh
w() { echo "\$ $*"; sh -c "$*"; }
# the trace without its comment header
body() { grep -v '^#' "${1:-$T/trace}"; }
reset_ftrace() {
	echo 0 > $T/tracing_on
	echo nop > $T/current_tracer
	echo > $T/set_ftrace_filter
	echo > $T/set_ftrace_notrace
	echo > $T/set_graph_function
	echo > $T/set_ftrace_pid
	echo > $T/set_event_pid
	echo > $T/set_event
	echo 0 > $T/max_graph_depth
	echo > $T/trace
	echo 1 > $T/tracing_on
}
