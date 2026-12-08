#!/bin/sh
# kprobes.sh - three ways to probe a kernel function, and one for user space:
#  1. a module calling register_kprobe()/register_kretprobe()
#  2. kprobe events written into tracefs (no code at all, 2.6.33+)
#  3. the same with BTF argument names (CONFIG_PROBE_EVENTS_BTF_ARGS, 6.x)
#  4. a uprobe on a function of a user-space binary (3.5+)
# SPDX-License-Identifier: BSD-3-Clause
set -eu
D=$(cd "$(dirname "$0")/.." && pwd)
T=/sys/kernel/tracing
run() { echo "\$ $*"; "$@"; }
w() { echo "\$ $*"; sh -c "$*"; }
dmesg -C
# an oops calls tracing_off() (oops_enter()) to freeze the evidence:
# after oops-capture.sh, tracing must be switched on again
run cat $T/tracing_on
w "echo 1 > $T/tracing_on"

echo "== 1. kprobe module"
run grep -w do_sys_openat2 /proc/kallsyms
run insmod "$D/kprobe_demo/kprobe_demo.ko" comm=cat
run cat /etc/hostname
run rmmod kprobe_demo
run dmesg
w "grep -c . /sys/kernel/debug/kprobes/blacklist"

echo "== 2. kprobe events in tracefs"
echo > $T/trace
w "echo 'p:myopen do_sys_openat2 dfd=\$arg1:s32 path=+0(\$arg2):ustring' >> $T/kprobe_events"
w "echo 'r:myopen_ret do_sys_openat2 fd=\$retval:s32' >> $T/kprobe_events"
run cat $T/kprobe_events
run cat $T/events/kprobes/myopen/format
w "echo 'comm == \"cat\"' > $T/events/kprobes/filter"
w "echo 1 > $T/events/kprobes/enable"
run cat /etc/hostname /nonexistent || true
w "echo 0 > $T/events/kprobes/enable"
echo "\$ grep -v '^#' $T/trace"
grep -v '^#' $T/trace || true
run cat $T/kprobe_profile
w "echo 0 > $T/events/kprobes/filter"
w "echo > $T/kprobe_events"

echo "== 3. BTF-typed arguments: \$arg* expands to the real parameter names"
echo > $T/trace
w "echo 'p:openbtf do_sys_openat2 \$arg*' > $T/kprobe_events"
run cat $T/kprobe_events
# fprobe events (f:, 6.5+): function entry/exit through ftrace, no int3
fp=0
w "echo 'f:vfsret vfs_read%return \$retval' >> $T/dynamic_events" && fp=1 \
	|| echo "  (fprobe events need CONFIG_FPROBE_EVENTS: not in this kernel)"
run cat $T/dynamic_events
w "echo 'comm == \"cat\"' > $T/events/kprobes/openbtf/filter"
w "echo 1 > $T/events/kprobes/openbtf/enable"
if [ $fp = 1 ]; then
	w "echo 'comm == \"cat\"' > $T/events/fprobes/vfsret/filter"
	w "echo 1 > $T/events/fprobes/vfsret/enable"
fi
run cat /etc/hostname
w "echo 0 > $T/events/kprobes/openbtf/enable"
[ $fp = 1 ] && w "echo 0 > $T/events/fprobes/vfsret/enable"
grep -v '^#' $T/trace | head -6 || true
[ $fp = 1 ] && w "echo '-:fprobes/vfsret' >> $T/dynamic_events"
w "echo > $T/kprobe_events"

echo "== 4. uprobe on compute() in a user binary"
echo > $T/trace
B=/work/uprobe_target
run cc -O2 -g -o $B "$D/uprobe/uprobe_target.c"
# the probe address is a file offset: for this PIE binary the .text
# virtual address equals the file offset (first PT_LOAD maps offset 0)
off=$(nm $B | awk '$3 == "compute" { print $1 }')
w "echo 'p:compute $B:0x$off x=%di:s64 tag=+0(%si):string' > $T/uprobe_events"
w "echo 'r:compute_ret $B:0x$off r=\$retval:s64' >> $T/uprobe_events"
run cat $T/uprobe_events
w "echo 1 > $T/events/uprobes/enable"
run $B 3
w "echo 0 > $T/events/uprobes/enable"
grep -v '^#' $T/trace || true
w "echo > $T/uprobe_events"
