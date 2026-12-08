#!/bin/sh
# pressure.sh - kernel-side accounting worth knowing: PSI (/proc/pressure),
# delay accounting (taskstats, getdelays), schedstats (/proc/PID/schedstat)
# and lock_stat (/proc/lock_stat, CONFIG_LOCK_STAT).
# SPDX-License-Identifier: BSD-3-Clause
set -eu
run() { echo "\$ $*"; "$@"; }
cd /tmp
echo "== PSI: share of time tasks were stalled on cpu, memory, io"
run cat /proc/pressure/cpu
stress-ng --cpu 6 --timeout 4s > /dev/null 2>&1
run cat /proc/pressure/cpu /proc/pressure/memory /proc/pressure/io

echo "== delay accounting: per-task wait times (sysctl kernel.task_delayacct)"
run sysctl -w kernel.task_delayacct=1
GD=${GETDELAYS:-/work/getdelays}
stress-ng --cpu 4 --timeout 3s > /dev/null 2>&1 &
sleep 1.5
pid=$(pgrep -n stress-ng-cpu || pgrep -n stress-ng)
run "$GD" -d -p "$pid" | head -22
wait || true
echo "== schedstats: run time, run-queue wait, timeslices of a task"
sh -c 'i=0; while [ $i -lt 300000 ]; do i=$((i+1)); done; cat /proc/self/schedstat' &
wait
run sh -c 'grep -E "^(se.sum_exec_runtime|se.nr_migrations|nr_switches|nr_voluntary|nr_involuntary)" /proc/1/sched'

echo "== lock_stat: contention and hold times per lock class"
run sysctl -w kernel.lock_stat=1
sh -c 'for i in 1 2 3 4; do ls -R /usr > /dev/null 2>&1 & done; wait'
run sysctl -w kernel.lock_stat=0
echo "\$ head -4 /proc/lock_stat; grep -A0 ':' /proc/lock_stat | sort -k3 -nr | head -6"
head -4 /proc/lock_stat
grep -E '^ +[^ ].*:' /proc/lock_stat | sort -t: -k2 -k1 | awk 'NF > 10' | sort -k3 -nr | head -6 | cut -c1-160
