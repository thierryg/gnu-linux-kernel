#!/bin/sh
# tracefs-tour.sh - the files of /sys/kernel/tracing and what they hold.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
. "$(dirname "$0")/lib.sh"
reset_ftrace
run mount -t tracefs
run ls -ld $T
run ls $T
run cat $T/available_tracers $T/current_tracer $T/tracing_on
run cat $T/buffer_size_kb $T/buffer_total_size_kb $T/buffer_subbuf_size_kb
run cat $T/trace_clock $T/timestamp_mode
run cat $T/tracing_cpumask
run ls $T/options
echo "\$ cat $T/trace_options | tr '\\n' ' '"
tr '\n' ' ' < $T/trace_options; echo
echo "\$ wc -l available_filter_functions available_events"
wc -l $T/available_filter_functions $T/available_events
w "grep -m3 vfs_read $T/available_filter_functions_addrs"
w "grep -c : $T/available_events"
w "ls $T/events | head -12"
run ls $T/per_cpu/cpu0
run cat $T/per_cpu/cpu0/stats
run head -4 $T/saved_cmdlines
run cat $T/saved_cmdlines_size
run head -3 $T/printk_formats
run cat $T/dyn_ftrace_total_info

echo "== trace_marker: user space writes into the ring buffer"
w "echo 'hello from user space' > $T/trace_marker"
w "echo 1 > $T/events/sched/sched_process_exec/enable"
/bin/true
w "echo 'after /bin/true' > $T/trace_marker"
w "echo 0 > $T/events/sched/sched_process_exec/enable"
body | tail -3

echo "== trace_pipe: a consuming read (the events are gone afterwards)"
w "echo 'one line for trace_pipe' > $T/trace_marker"
run timeout 1 cat $T/trace_pipe || true
echo "\$ grep -c 'one line' $T/trace   (after the consuming read)"
grep -c 'one line' $T/trace || true

echo "== instances: independent ring buffers with their own settings"
run mkdir $T/instances/demo
run ls $T/instances/demo
w "echo 1 > $T/instances/demo/events/sched/sched_process_exec/enable"
/bin/true
w "grep -v '^#' $T/instances/demo/trace | tail -1"
echo "\$ grep -c sched_process_exec $T/trace   (top-level buffer untouched)"
grep -c sched_process_exec $T/trace || true
w "echo 0 > $T/instances/demo/events/sched/sched_process_exec/enable"
run rmdir $T/instances/demo

echo "== snapshot: swap the live buffer with a spare one"
w "echo 'before snapshot' > $T/trace_marker"
w "echo 1 > $T/snapshot"
w "echo 'after snapshot' > $T/trace_marker"
echo "\$ grep -o 'tracing_mark_write: .*' $T/snapshot"
grep -o 'tracing_mark_write: .*' $T/snapshot
echo "\$ grep -o 'tracing_mark_write: .*' $T/trace"
grep -o 'tracing_mark_write: .*' $T/trace
w "echo 0 > $T/snapshot"

echo "== error_log: why a command was refused"
w "echo 'p:bad no_such_function_xyz' >> $T/kprobe_events" || true
run cat $T/error_log
w "echo > $T/error_log"

echo "== buffer size and overwrite mode"
w "echo 2048 > $T/buffer_size_kb"
run cat $T/buffer_size_kb $T/buffer_total_size_kb
w "echo 1408 > $T/buffer_size_kb"
run cat $T/options/overwrite
