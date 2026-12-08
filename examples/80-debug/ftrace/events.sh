#!/bin/sh
# events.sh - trace events: enabling, formats, filters, triggers, histograms,
# synthetic events, event probes (eprobes) and tracepoint probes.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
D=$(cd "$(dirname "$0")/.." && pwd)
. "$D/ftrace/lib.sh"
E=$T/events
reset_ftrace

echo "== an event directory and its format"
run ls $E/sched/sched_switch
run cat $E/sched/sched_switch/format
run cat $E/sched/sched_switch/id

echo "== three ways to enable: set_event, enable files, a whole subsystem"
w "echo 'sched:sched_process_exec syscalls:sys_enter_openat' > $T/set_event"
run cat $T/set_event
w "echo > $T/set_event"
w "echo 1 > $E/sched/enable"
echo "\$ grep -c . $T/set_event"; grep -c . $T/set_event
w "echo 0 > $E/sched/enable"
echo > $T/trace

echo "== filters: fields, common_pid, comm, string globs, && ||"
w "echo 'comm == \"cat\" && !(flags & 0x80000)' > $E/syscalls/sys_enter_openat/filter"
w "echo 1 > $E/syscalls/sys_enter_openat/enable"
run cat /etc/hostname /proc/version
w "echo 0 > $E/syscalls/sys_enter_openat/enable"
body || true
run cat $E/syscalls/sys_enter_openat/filter
echo > $T/trace
echo "-- string globs work on string fields (char[] / __data_loc), not on user pointers"
w "echo 'filename ~ \"*/tr*\"' > $E/sched/sched_process_exec/filter"
w "echo 1 > $E/sched/sched_process_exec/enable"
/bin/true; /usr/bin/tr a b < /dev/null; /bin/false || true
w "echo 0 > $E/sched/sched_process_exec/enable"
body || true
w "echo 0 > $E/sched/sched_process_exec/filter"
w "echo 0 > $E/syscalls/sys_enter_openat/filter"
w "echo 'bad_field == 1' > $E/syscalls/sys_enter_openat/filter" || true
run tail -3 $T/error_log
echo > $T/trace

echo "== set_event_pid: events of one process only (+ event-fork for children)"
w "echo $$ > $T/set_event_pid"
w "echo 'common_pid != 0' > $E/syscalls/sys_enter_write/filter"
w "echo 1 > $E/syscalls/sys_enter_write/enable"
echo "from the traced shell" > /dev/null	# builtin: this PID
/bin/echo "from a child" > /dev/null		# another PID: not traced
w "echo 0 > $E/syscalls/sys_enter_write/enable"
echo "\$ grep -c sys_write $T/trace"; grep -c sys_write $T/trace || true
body | grep sys_write | awk '{print $1}' | sort | uniq -c
echo > $T/trace
w "echo 1 > $T/options/event-fork"
w "echo 1 > $E/syscalls/sys_enter_write/enable"
/bin/echo "from a child" > /dev/null
w "echo 0 > $E/syscalls/sys_enter_write/enable"
body | grep sys_write | awk '{print $1}' | sort | uniq -c
w "echo 0 > $T/options/event-fork"
w "echo 0 > $E/syscalls/sys_enter_write/filter"
echo > $T/set_event_pid
reset_ftrace

echo "== triggers: stacktrace, traceoff, snapshot, enable_event"
w "echo 'stacktrace:1 if comm == \"cat\"' > $E/syscalls/sys_enter_openat/trigger"
w "echo 1 > $E/syscalls/sys_enter_openat/enable"
run cat /etc/hostname
w "echo 0 > $E/syscalls/sys_enter_openat/enable"
run cat $E/syscalls/sys_enter_openat/trigger
body | head -14
w "echo '!stacktrace:1 if comm == \"cat\"' > $E/syscalls/sys_enter_openat/trigger"
echo > $T/trace
# enable_event: start tracing sched_switch when "cat" execs, for its life
w "echo 'enable_event:sched:sched_switch:1 if comm == \"cat\"' > $E/sched/sched_process_exec/trigger"
w "echo 'traceoff:1 if comm == \"cat\"' > $E/sched/sched_process_exit/trigger"
w "echo 1 > $E/sched/sched_process_exec/enable"
w "echo 1 > $E/sched/sched_process_exit/enable"
run cat /etc/hostname
run cat $T/tracing_on
body | grep -E 'sched_process|sched_switch' | head -6
w "echo '!enable_event:sched:sched_switch:1 if comm == \"cat\"' > $E/sched/sched_process_exec/trigger"
w "echo '!traceoff:1 if comm == \"cat\"' > $E/sched/sched_process_exit/trigger"
reset_ftrace
echo 0 > $E/sched/enable

if [ ! -e $E/kmem/kmalloc/hist ]; then
	echo "(CONFIG_HIST_TRIGGERS is off: no histograms)"; exit 0
fi
echo "== hist triggers: aggregate in the kernel, no event stored"
w "echo 'hist:keys=common_pid.execname:vals=hitcount:sort=hitcount.descending' > $E/raw_syscalls/sys_enter/trigger"
w 'for i in 1 2 3; do cat /etc/hostname; done > /dev/null'
head -16 $E/raw_syscalls/sys_enter/hist
w "echo '!hist:keys=common_pid.execname:vals=hitcount:sort=hitcount.descending' > $E/raw_syscalls/sys_enter/trigger"

echo "-- syscalls by number for one command, with .syscall names"
w "echo 'hist:keys=id.syscall:vals=hitcount:sort=hitcount.descending if comm == \"ls\"' > $E/raw_syscalls/sys_enter/trigger"
run ls / > /dev/null
head -14 $E/raw_syscalls/sys_enter/hist
w "echo '!hist:keys=id.syscall:vals=hitcount:sort=hitcount.descending if comm == \"ls\"' > $E/raw_syscalls/sys_enter/trigger"

echo "-- kmalloc bytes per call site (.sym), largest first"
w "echo 'hist:keys=call_site.sym:vals=bytes_req,bytes_alloc:sort=bytes_alloc.descending' > $E/kmem/kmalloc/trigger"
w 'ls -lR /usr/share/doc > /dev/null 2>&1; true'
head -14 $E/kmem/kmalloc/hist
w "echo '!hist:keys=call_site.sym:vals=bytes_req,bytes_alloc:sort=bytes_alloc.descending' > $E/kmem/kmalloc/trigger"

echo "-- read sizes as a log2 histogram (.log2 modifier)"
w "echo 'hist:keys=count.log2:sort=count if comm == \"dd\"' > $E/syscalls/sys_enter_read/trigger"
w 'dd if=/dev/zero of=/dev/null bs=4k count=100 2>/dev/null; dd if=/dev/zero of=/dev/null bs=64k count=20 2>/dev/null'
head -12 $E/syscalls/sys_enter_read/hist
w "echo '!hist:keys=count.log2:sort=count if comm == \"dd\"' > $E/syscalls/sys_enter_read/trigger"

echo "== synthetic event: wakeup latency of a task, with onmax()"
w "echo 'wakeup_lat pid_t pid; u64 lat; char comm[16]' >> $T/synthetic_events"
run cat $T/synthetic_events
w "echo 'hist:keys=pid:ts0=common_timestamp.usecs if comm == \"sleeper\"' > $E/sched/sched_waking/trigger"
w "echo 'hist:keys=next_pid:lat=common_timestamp.usecs-\$ts0:onmatch(sched.sched_waking).trace(wakeup_lat,next_pid,\$lat,next_comm):onmax(\$lat).save(prev_comm,prev_pid) if next_comm == \"sleeper\"' > $E/sched/sched_switch/trigger"
w "echo 'hist:keys=lat.buckets=10:sort=lat' > $E/synthetic/wakeup_lat/trigger"
w "echo 1 > $E/synthetic/wakeup_lat/enable"
# "sleeper": a shell renamed by exec -a is not portable; copy sleep instead
cp /bin/sleep /tmp/sleeper
w 'for i in $(seq 20); do /tmp/sleeper 0.01; done'
w "echo 0 > $E/synthetic/wakeup_lat/enable"
body | grep wakeup_lat | head -4
run cat $E/synthetic/wakeup_lat/hist
echo "\$ grep -A3 'max:' $E/sched/sched_switch/hist | head -6"
grep -A3 'max:' $E/sched/sched_switch/hist | head -6
w "echo '!hist:keys=lat.buckets=10:sort=lat' > $E/synthetic/wakeup_lat/trigger"
w "echo '!hist:keys=next_pid:lat=common_timestamp.usecs-\$ts0:onmatch(sched.sched_waking).trace(wakeup_lat,next_pid,\$lat,next_comm):onmax(\$lat).save(prev_comm,prev_pid) if next_comm == \"sleeper\"' > $E/sched/sched_switch/trigger"
w "echo '!hist:keys=pid:ts0=common_timestamp.usecs if comm == \"sleeper\"' > $E/sched/sched_waking/trigger"
w "echo '!wakeup_lat' >> $T/synthetic_events"
reset_ftrace

echo "== eprobe: a new event built on an existing one (dereference fields)"
w "echo 'e:openfile syscalls/sys_enter_openat file=+0(\$filename):ustring' >> $T/dynamic_events"
run cat $T/dynamic_events
w "echo 'comm == \"cat\"' > $E/eprobes/openfile/filter"
w "echo 1 > $E/eprobes/openfile/enable"
run cat /etc/hostname
w "echo 0 > $E/eprobes/openfile/enable"
body | head -4
w "echo '-:openfile' >> $T/dynamic_events"
reset_ftrace

echo "== tracepoint probe (t:): attach to a tracepoint that has no event"
w "echo 't:mytp sched_set_state_tp' >> $T/dynamic_events" || \
	echo "  (not available)"
run cat $T/dynamic_events
w "echo > $T/dynamic_events"
