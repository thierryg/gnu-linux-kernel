#!/bin/sh
# cyclictest.sh - wake-up latency of a SCHED_FIFO thread under load, for
# each preemption mode accepted by this PREEMPT_DYNAMIC kernel (switched at
# run time through debugfs). Numbers from a KVM guest: compare modes with
# each other, not with bare metal.
# usage: cyclictest.sh [loops]   (root)
# SPDX-License-Identifier: BSD-3-Clause
set -eu
LOOPS=${1:-5000}
P=/sys/kernel/debug/sched/preempt
echo "available: $(cat $P)"
for m in none voluntary; do
    if echo $m > $P 2>/dev/null; then echo "mode $m accepted"
    else echo "echo $m > $P: rejected (only full/lazy on x86 since 7.0)"; fi
done
# two rounds, alternating, to see the run-to-run noise of a VM
for m in lazy full lazy full; do
    echo $m > $P
    echo "== preempt=$m ($(cat $P)), stress-ng --cpu 2 --vm 1 in background =="
    stress-ng --cpu 2 --vm 1 --vm-bytes 64M --timeout 30s >/dev/null 2>&1 &
    st=$!
    sleep 1
    # 1 thread, SCHED_FIFO 90, 500 us period, memory locked, quiet summary
    cyclictest -m -q -p 90 -t 1 -i 500 -l "$LOOPS" -h 2000 2>/dev/null \
        | grep -E '^# (Min|Avg|Max) Latencies|^# Histogram Overflows' \
        | sed 's/^# /  /'
    kill $st 2>/dev/null || true
    wait $st 2>/dev/null || true
done
