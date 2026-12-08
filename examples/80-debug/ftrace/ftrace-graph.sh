#!/bin/sh
# ftrace-graph.sh - function_graph trace of one kernel function, for one
# command only (its PID and children), with call depth and durations.
#   ftrace-graph.sh [-d DEPTH] FUNCTION COMMAND [ARGS...]
# e.g. ftrace-graph.sh -d 3 do_sys_openat2 cat /etc/hostname
# SPDX-License-Identifier: BSD-3-Clause
set -eu
T=/sys/kernel/tracing
depth=0
if [ "$1" = "-d" ]; then depth=$2; shift 2; fi
func=$1; shift

grep -qx "$func" $T/available_filter_functions || {
	echo "$func is not traceable (inlined, notrace or unknown)" >&2; exit 1; }
echo 0 > $T/tracing_on
echo nop > $T/current_tracer
echo > $T/trace
echo "$func" > $T/set_graph_function
echo "$depth" > $T/max_graph_depth
echo 1 > $T/options/function-fork	# follow the children of the PID
echo 1 > $T/options/funcgraph-proc	# show the task in each line
echo function_graph > $T/current_tracer
# The child writes its own PID into set_ftrace_pid, then execs the
# command: only that process is traced, from its first instruction.
sh -c "echo \$\$ > $T/set_ftrace_pid; echo 1 > $T/tracing_on; exec \"\$@\"" \
	sh "$@" > /dev/null
echo 0 > $T/tracing_on
grep -v '^#' $T/trace
# restore the defaults
echo nop > $T/current_tracer
echo > $T/set_graph_function
echo > $T/set_ftrace_pid
echo 0 > $T/max_graph_depth
echo 0 > $T/options/function-fork
echo 0 > $T/options/funcgraph-proc
