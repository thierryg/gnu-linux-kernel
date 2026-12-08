#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# kthreads.sh - kernel threads of the running system, grouped by family
# (the name up to the first '/', ':' or '-'), with scheduling class/priority
# and whether they are bound to one CPU.
#
#   kthreads.sh [PATTERN]   with PATTERN: details of the matching threads
set -eu
if [ $# -ge 1 ]; then
    ps -o pid,ppid,cls,rtprio,ni,psr,stat,comm --ppid 2 -p 2 |
        awk -v p="$1" 'NR == 1 || $NF ~ p'
    for pid in $(ps -o pid= -o comm= --ppid 2 | awk -v p="$1" '$2 ~ p { print $1 }'); do
        printf '%-6s %-24s %s\n' "$pid" "$(cat /proc/$pid/comm)" \
            "$(grep Cpus_allowed_list /proc/$pid/status)"
    done
    exit 0
fi
nk=$(ps -o pid= --ppid 2 | wc -l)
nu=$(ps -e -o ppid= | awk '$1 != 2' | wc -l)
echo "kernel threads: $nk (+ kthreadd), user processes: $nu"
ps -o cls=,rtprio=,comm= --ppid 2 | awk '
    { name = $3; sub(/[\/:-].*/, "", name); n[name]++
      cls[name] = $1 ($2 == "-" ? "" : "/" $2) }
    END { for (k in n) printf "%5d  %-8s %s\n", n[k], cls[k], k }' | sort -k1,1nr -k3
