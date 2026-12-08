#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# wq-list.sh - workqueues visible in sysfs (WQ_SYSFS ones) with their
# attributes, and the kworker pools that currently exist.
#   kworker/C:N    per-CPU pool of CPU C, worker N  (suffix H: high priority)
#   kworker/uP:N   unbound pool P                    (R-name: rescuer thread)
set -eu
for d in /sys/bus/workqueue/devices/*; do
    printf '%-20s' "${d##*/}"
    for a in per_cpu max_active nice cpumask affinity_scope affinity_strict; do
        [ -r "$d/$a" ] && printf ' %s=%s' "$a" "$(cat "$d/$a")"
    done
    echo
done
echo "kworkers: $(pgrep -c '^kworker/') total"
ps -o comm= --ppid 2 | awk '/^kworker\// {
        n = $0; sub(/^kworker\//, "", n); sub(/-.*/, "", n)
        if (n ~ /^R/) k = "rescuers (R-*)"
        else if (n ~ /^u/) k = "unbound pools (u*)"
        else if (n ~ /H$/) k = "per-CPU high-prio (C:NH)"
        else k = "per-CPU normal (C:N)"
        c[k]++ } END { for (k in c) printf "  %-26s %d\n", k, c[k] }' | sort
