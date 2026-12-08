#!/bin/sh
# syscall-trace.sh - the supported ways to watch system calls on 7.3:
#   1. the syscall table source and the x86-64 entry symbols;
#   2. strace: "everything goes through system calls" (a su session);
#   3. ftrace syscall tracepoints (sys_enter_openat) with a filter;
#   4. ftrace dynamic kprobe events on do_sys_openat2 (+ return value);
#   5. function_graph tracing of one syscall;
#   6. bpftrace on the syscall tracepoints.
# usage: syscall-trace.sh [KSRC]   (root, tracefs at /sys/kernel/tracing)
# SPDX-License-Identifier: BSD-3-Clause
set -eu
KSRC=${1:-/opt/linux}
T=/sys/kernel/tracing
TBL=$KSRC/arch/x86/entry/syscalls/syscall_64.tbl

echo "== 1. syscall_64.tbl: $(grep -c '^[0-9]' "$TBL") entries, highest number" \
     "$(awk '/^[0-9]/ {n=$1} END{print n}' "$TBL") =="
sp='[[:space:]]+'
grep -E "^[0-9]+$sp(common|64)$sp(read|getppid|openat|openat2|clone3|fchroot)$sp" \
    "$TBL" | sed 's/^/  /'

echo
echo "== 2. strace -f of 'su -s /bin/true nobody' (login-like sequence) =="
strace -f -e trace=openat,setgid,setuid,setgroups,execve,clone,clone3 \
    -e signal=none -o /tmp/su.trace su -s /bin/true nobody || true
grep -E 'passwd|group|shadow|set[ug]id|setgroups|execve|clone' /tmp/su.trace \
    | sed -E 's/^[0-9]+ +/  /' | uniq | head -20
echo "  syscalls made by 'ls /' (strace -c, top 8):"
strace -c -o /tmp/ls.count ls / >/dev/null
awk 'NR > 2 && $NF != "total" && $1 !~ /^-/ {print $(NF), $(NF-1) - 0}' /tmp/ls.count \
    | sort -k2,2nr | head -8 | awk '{printf "    %-16s %s calls\n", $1, $2}'

# trace lines without the CPU, flags and timestamp columns
show_trace() {
    grep -v '^#' $T/trace \
        | sed -E 's/^ +//; s/ +\[[0-9]+\] [^ ]+ +[0-9.]+: / /; s/^/  /'
}
reset() {
    echo 0 > $T/tracing_on
    echo > $T/trace
}
echo
echo "== 3. tracepoint syscalls:sys_enter_openat, filter comm == \"cat\" =="
reset
echo 'comm == "cat"' > $T/events/syscalls/sys_enter_openat/filter
echo 1 > $T/events/syscalls/sys_enter_openat/enable
echo 1 > $T/tracing_on
cat /proc/sys/kernel/ostype >/dev/null
echo 0 > $T/tracing_on
echo 0 > $T/events/syscalls/sys_enter_openat/enable
echo 0 > $T/events/syscalls/sys_enter_openat/filter
show_trace

echo
echo "== 4. kprobe events: do_sys_openat2 entry (args) and return =="
reset
echo 'p:p4/open do_sys_openat2 dfd=%di:s32 name=+0(%si):ustring' >> $T/kprobe_events
echo 'r:p4/open_ret do_sys_openat2 ret=$retval:s32' >> $T/kprobe_events
echo 'comm == "cat"' > $T/events/p4/filter
echo 1 > $T/events/p4/enable
echo 1 > $T/tracing_on
cat /proc/sys/kernel/ostype /nonexistent >/dev/null 2>&1 || true
echo 0 > $T/tracing_on
echo 0 > $T/events/p4/enable
show_trace
echo '-:p4/open' >> $T/kprobe_events
echo '-:p4/open_ret' >> $T/kprobe_events

echo
echo "== 5. function_graph of __x64_sys_openat in 'cat' (depth 3) =="
reset
echo function_graph > $T/current_tracer
echo 3 > $T/max_graph_depth
echo __x64_sys_openat > $T/set_graph_function
echo 1 > $T/tracing_on
sh -c 'echo $$ > '$T'/set_ftrace_pid; exec cat /proc/sys/kernel/ostype' >/dev/null
echo 0 > $T/tracing_on
grep -v '^#' $T/trace | head -24 \
    | sed 's/^/  /'
echo nop > $T/current_tracer
echo > $T/set_graph_function
echo > $T/set_ftrace_pid
echo 0 > $T/max_graph_depth
echo 1 > $T/tracing_on

echo
echo "== 6. bpftrace: openat() of 'cat' through the syscall tracepoint =="
bpftrace -q -e 'tracepoint:syscalls:sys_enter_openat /comm == "cat"/
    { printf("  %s openat(%s)\n", comm, str(args.filename)); }' \
    -c 'cat /proc/sys/kernel/ostype' 2>&1 | grep -v -E '^(Linux)?$'
echo "  syscalls per name for 'ls /' (raw_syscalls + ksym of the table):"
bpftrace -q \
    -e 'tracepoint:raw_syscalls:sys_enter /comm == "ls"/ { @[args.id] = count(); }' \
    -c 'ls /' 2>/dev/null | grep -E '^@' | sort -t: -k2,2nr | head -6 \
    | while IFS= read -r l; do
          id=$(echo "$l" | sed -E 's/@\[([0-9]+)\].*/\1/')
          n=$(echo "$l" | sed -E 's/.*: *//')
          name=$(awk -v id="$id" '$1 == id && ($2 == "common" || $2 == "64") {
                         print $3 }' "$TBL")
          printf '    %-3s %-14s %s\n' "$id" "$name" "$n"
      done
