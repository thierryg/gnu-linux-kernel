#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# lockbench.sh - run lockbench.ko with 1, 2, 4 ... threads and tabulate
# ns per increment for each protection mode.
#
#   lockbench.sh MODULE.ko [ITERS] [THREADS...]
set -eu
ko=$1; iters=${2:-200000}; shift; [ $# -gt 0 ] && shift
[ $# -gt 0 ] || set -- 1 2 4
tmp=$(mktemp); trap 'rm -f "$tmp"' EXIT
for n in "$@"; do
    dmesg -C
    insmod "$ko" threads="$n" iters="$iters"
    rmmod lockbench
    dmesg | grep 'lockbench: threads=' | sed 's/.*lockbench: //' >> "$tmp"
done
echo "ns per increment (wall clock / total increments)," \
     "$(nproc) CPUs, $iters iterations per thread"
awk '{ split($1, t, "="); split($2, m, "="); v[m[2], t[2]] = $3
       if (!(m[2] in seen)) { seen[m[2]] = 1; order[++nm] = m[2] }
       if (!(t[2] in ts)) { ts[t[2]] = 1; th[++nt] = t[2] }
       if ($NF != "count-ok") bad = bad " " m[2] "/" t[2] }
     END { printf "%-10s", "mode"; for (j = 1; j <= nt; j++) printf " %9s", th[j] " thr"
           print ""
           for (i = 1; i <= nm; i++) { printf "%-10s", order[i]
               for (j = 1; j <= nt; j++) printf " %9s", v[order[i], th[j]]; print "" }
           print (bad == "" ? "all counters correct" : "WRONG COUNTS:" bad) }' "$tmp"
