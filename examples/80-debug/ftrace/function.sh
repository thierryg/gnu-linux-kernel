#!/bin/sh
# function.sh - the function and function_graph tracers: filters (names,
# globs, modules, notrace), PID filtering, function triggers, stack traces,
# arguments and return values.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
D=$(cd "$(dirname "$0")/.." && pwd)
. "$D/ftrace/lib.sh"
reset_ftrace

echo "== function tracer on two functions"
w "echo 'vfs_read vfs_write' > $T/set_ftrace_filter"
w "echo function > $T/current_tracer"
run cat /etc/hostname
w "echo 0 > $T/tracing_on"
body | grep ' cat-' | head -4
run cat $T/enabled_functions
reset_ftrace

echo "== globs: '*' at start/end/both; '!' or set_ftrace_notrace removes"
w "echo '*sys_openat*' > $T/set_ftrace_filter"
run cat $T/set_ftrace_filter
w "echo 'do_sys_open*' > $T/set_ftrace_filter"
w "echo '!do_sys_open' >> $T/set_ftrace_filter"
run cat $T/set_ftrace_filter
w "echo 'kmem_cache_*' > $T/set_ftrace_filter"
echo "\$ wc -l < $T/set_ftrace_filter"
wc -l < $T/set_ftrace_filter
w "echo '*rcu*' > $T/set_ftrace_notrace"
echo "\$ wc -l < $T/set_ftrace_notrace"
wc -l < $T/set_ftrace_notrace
reset_ftrace

echo "== :mod: - every function of one module"
run insmod "$D/tev_demo/tev_demo.ko"
w "echo ':mod:tev_demo' > $T/set_ftrace_filter"
run cat $T/set_ftrace_filter
w "echo function > $T/current_tracer"
sleep 0.2
w "echo 0 > $T/tracing_on"
body | head -4
run rmmod tev_demo
reset_ftrace

echo "== func_stack_trace: who calls this function?"
w "echo do_sys_openat2 > $T/set_ftrace_filter"
w "echo function > $T/current_tracer"
w "echo 1 > $T/options/func_stack_trace"
run cat /etc/hostname
w "echo 0 > $T/tracing_on"
body | grep -A8 ' cat-' | head -10
echo 0 > $T/options/func_stack_trace
reset_ftrace

echo "== func-args: function arguments from BTF (CONFIG_FUNCTION_TRACE_ARGS)"
w "echo do_sys_openat2 > $T/set_ftrace_filter"
w "echo 1 > $T/options/func-args"
w "echo function > $T/current_tracer"
run cat /etc/hostname
w "echo 0 > $T/tracing_on"
body | grep ' cat-' | head -3
echo 0 > $T/options/func-args
reset_ftrace

echo "== set_ftrace_pid: only one process (here: this shell)"
w "echo $$ > $T/set_ftrace_pid"
w "echo 'ksys_write' > $T/set_ftrace_filter"
w "echo function > $T/current_tracer"
echo "written by PID $$" > /dev/null
/bin/echo "a child, not traced (function-fork is off)" > /dev/null
w "echo 0 > $T/tracing_on"
body | head -4
reset_ftrace

echo "== function triggers: <func>:<command>[:count]"
w "echo 'do_sys_openat2:stacktrace:1' > $T/set_ftrace_filter"
run cat $T/set_ftrace_filter
run cat /etc/hostname
body | head -12
# removal must repeat the count as shown (count=0 once used up)
w "echo '!do_sys_openat2:stacktrace:0' >> $T/set_ftrace_filter"
# traceoff: freeze the buffer the first time a function runs
w "echo 1 > $T/events/sched/sched_switch/enable"
w "echo 'do_exit:traceoff:1' > $T/set_ftrace_filter"
w "sleep 0.1; true"
run cat $T/tracing_on
body | tail -2
w "echo '!do_exit:traceoff:0' >> $T/set_ftrace_filter"
reset_ftrace

echo "== function_graph: nesting and durations"
w "echo do_sys_openat2 > $T/set_graph_function"
w "echo 2 > $T/max_graph_depth"
w "echo function_graph > $T/current_tracer"
run cat /etc/hostname
w "echo 0 > $T/tracing_on"
body | head -12
echo "-- with funcgraph-abstime, funcgraph-proc, funcgraph-tail, funcgraph-retval"
echo > $T/trace
for o in funcgraph-abstime funcgraph-proc funcgraph-tail funcgraph-retval; do
	[ -e $T/options/$o ] && w "echo 1 > $T/options/$o"
done
w "echo 1 > $T/tracing_on"
run cat /etc/hostname
w "echo 0 > $T/tracing_on"
body | grep -E ' cat-' | head -8
echo "-- funcgraph-args: arguments on entry (BTF)"
echo > $T/trace
for o in funcgraph-abstime funcgraph-tail; do echo 0 > $T/options/$o; done
w "echo 1 > $T/options/funcgraph-args"
w "echo 1 > $T/tracing_on"
run cat /etc/hostname
w "echo 0 > $T/tracing_on"
body | grep -E ' cat-' | head -6
for o in funcgraph-proc funcgraph-retval funcgraph-args; do
	[ -e $T/options/$o ] && echo 0 > $T/options/$o
done
reset_ftrace

echo "== set_graph_notrace: hide a subtree"
w "echo do_sys_openat2 > $T/set_graph_function"
w "echo do_file_open > $T/set_graph_notrace"
w "echo 2 > $T/max_graph_depth"
w "echo function_graph > $T/current_tracer"
run cat /etc/hostname
w "echo 0 > $T/tracing_on"
body | head -8
echo > $T/set_graph_notrace
reset_ftrace

echo "== the ftrace-graph.sh helper: one function, one command"
run sh "$D/ftrace/ftrace-graph.sh" -d 4 vfs_read cat /etc/hostname
