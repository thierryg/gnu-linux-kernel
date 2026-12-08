#!/bin/sh
# sched-info.sh - what the scheduler of the running kernel looks like:
# preemption model, scheduling classes, EEVDF knobs, sched_ext state,
# policies of the tasks, and one task's /proc/PID/sched.
# usage: sched-info.sh [KSRC]   (run as root; debugfs mounted)
# SPDX-License-Identifier: BSD-3-Clause
set -eu
KSRC=${1:-/opt/linux}
D=/sys/kernel/debug/sched

echo "== kernel and preemption model =="
echo "uname -v: $(uname -v)"
if [ -r $D/preempt ]; then
    echo "$D/preempt: $(cat $D/preempt)   (current mode in parentheses)"
fi
if [ -e /sys/kernel/realtime ]; then
    echo "/sys/kernel/realtime: $(cat /sys/kernel/realtime)"
else
    echo "/sys/kernel/realtime: absent (an -rt patch file, not in mainline)"
fi
zcat /proc/config.gz 2>/dev/null \
    | grep -E '^CONFIG_(PREEMPT[A-Z_]*|HZ|NO_HZ[A-Z_]*|SCHED_CLASS_EXT)=' \
    | tr '\n' ' '
echo

echo
echo "== scheduling classes, in priority order (linker order of vmlinux) =="
grep -E ' [a-z]+_sched_class$' /proc/kallsyms | sort | awk '{print "  " $3}'

echo
echo "== EEVDF / fair class knobs ($D) =="
for f in base_slice_ns migration_cost_ns nr_migrate tunable_scaling; do
    [ -r $D/$f ] && printf '  %-18s %s\n' "$f" "$(cat $D/$f)"
done
echo "  features: $(cat $D/features)"

echo
echo "== nice -> weight table (sched_prio_to_weight[], $KSRC/kernel/sched/core.c) =="
awk '/^const int sched_prio_to_weight/ {on=1; next} on && /};/ {exit}
     on {gsub(/\/\*[^*]*\*\//, ""); gsub(/,/, " "); for (i = 1; i <= NF; i++) w[n++] = $i}
     END {for (i = 0; i < n; i++)
            printf "  nice %3d: %6d%s", i - 20, w[i], (i % 5 == 4) ? "\n" : ""}' \
    "$KSRC/kernel/sched/core.c"

echo
echo "== sched_ext (/sys/kernel/sched_ext) =="
for f in state switch_all nr_rejected enable_seq; do
    printf '  %-12s %s\n' "$f" "$(cat /sys/kernel/sched_ext/$f)"
done
if [ -r /sys/kernel/sched_ext/root/ops ]; then
    echo "  root/ops     $(cat /sys/kernel/sched_ext/root/ops)"
fi

echo
echo "== policies of the tasks (ps cls: TS=other B=batch IDL=idle FF=fifo RR DLN EXT) =="
ps -eLo cls= | sort | uniq -c | awk '{printf "  %-4s %d threads\n", $2, $1}'
ps -eLo pid,cls,rtprio,ni,pri,comm | awk 'NR==1 || $2 != "TS"' | head -12

echo
echo "== /proc/PID/sched of a CPU hog at nice 5 =="
nice -n 5 sh -c 'while :; do :; done' &
hog=$!
sleep 1
f='se\.(exec_start|vruntime|sum_exec_runtime|deadline|slice|nr_migrations|load\.weight)'
f="$f|nr_switches|nr_voluntary_switches|nr_involuntary_switches|policy|prio"
grep -E "^($f)" \
    /proc/$hog/sched
kill $hog
