#!/bin/sh
# recipes.sh - everyday questions answered with ftrace alone.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
D=$(cd "$(dirname "$0")/.." && pwd)
. "$D/ftrace/lib.sh"
E=$T/events
reset_ftrace

echo "== 1. Who calls kfree_skb_reason? (stack trace of each caller, counted)"
if [ -e $E/skb/kfree_skb/hist ]; then
	w "echo 'hist:keys=common_stacktrace:vals=hitcount' > $E/skb/kfree_skb/trigger"
	w 'echo x | nc -q0 -u 127.0.0.1 9 2>/dev/null; ping -c 2 -W 1 127.0.0.2 > /dev/null || true'
	head -24 $E/skb/kfree_skb/hist
	w "echo '!hist:keys=common_stacktrace:vals=hitcount' > $E/skb/kfree_skb/trigger"
fi

echo "== 2. What does one system call do inside the kernel?"
run sh "$D/ftrace/ftrace-graph.sh" -d 2 __x64_sys_getcwd /bin/pwd

echo "== 3. Duration histogram of vfs_read for one command (fprobe + hist)"
if grep -q 'f\[:\[' $T/README && [ -e $T/synthetic_events ]; then
	w "echo 'f:rd_in vfs_read' >> $T/dynamic_events"
	w "echo 'f:rd_out vfs_read%return ret=\$retval' >> $T/dynamic_events"
	w "echo 'rd_lat u64 lat' >> $T/synthetic_events"
	w "echo 'hist:keys=common_pid:t0=common_timestamp.usecs if comm == \"dd\"' > $E/fprobes/rd_in/trigger"
	w "echo 'hist:keys=common_pid:lat=common_timestamp.usecs-\$t0:onmatch(fprobes.rd_in).trace(rd_lat,\$lat) if comm == \"dd\"' > $E/fprobes/rd_out/trigger"
	w "echo 'hist:keys=lat.log2:sort=lat' > $E/synthetic/rd_lat/trigger"
	w 'dd if=/dev/zero of=/dev/null bs=4k count=2000 2>/dev/null; dd if=/dev/urandom of=/dev/null bs=1M count=20 2>/dev/null'
	head -16 $E/synthetic/rd_lat/hist
	w "echo '!hist:keys=lat.log2:sort=lat' > $E/synthetic/rd_lat/trigger"
	w "echo '!hist:keys=common_pid:lat=common_timestamp.usecs-\$t0:onmatch(fprobes.rd_in).trace(rd_lat,\$lat) if comm == \"dd\"' > $E/fprobes/rd_out/trigger"
	w "echo '!hist:keys=common_pid:t0=common_timestamp.usecs if comm == \"dd\"' > $E/fprobes/rd_in/trigger"
	w "echo '!rd_lat' >> $T/synthetic_events"
	w "echo > $T/dynamic_events"
fi

echo "== 4. Trace only while a condition holds: from the first plain open to exit"
w "echo 0 > $T/tracing_on"
w "echo 'traceon:1 if comm == \"cat\" && flags == 0' > $E/syscalls/sys_enter_openat/trigger"
w "echo 'traceoff:1 if comm == \"cat\"' > $E/sched/sched_process_exit/trigger"
w "echo 'syscalls:sys_enter_openat syscalls:sys_enter_read syscalls:sys_enter_close sched:sched_process_exit' > $T/set_event"
run cat /etc/hostname
run cat $T/tracing_on
body | grep ' cat-' | head -8
w "echo '!traceon:1 if comm == \"cat\" && flags == 0' > $E/syscalls/sys_enter_openat/trigger"
w "echo '!traceoff:1 if comm == \"cat\"' > $E/sched/sched_process_exit/trigger"
reset_ftrace

echo "== 5. What does a module's function call? (function_graph on tev_work)"
run insmod "$D/tev_demo/tev_demo.ko"
# :mod: works in set_ftrace_filter, not in set_graph_function: name it
w "echo tev_work > $T/set_graph_function"
w "echo function_graph > $T/current_tracer"
sleep 0.15
w "echo 0 > $T/tracing_on"
body | head -14
run rmmod tev_demo
reset_ftrace

echo "== 6. Dump the trace to the console on oops: ftrace_dump_on_oops"
run cat /proc/sys/kernel/ftrace_dump_on_oops
echo "(shown in the boot-time tracing run: ftrace-boot.sh)"
