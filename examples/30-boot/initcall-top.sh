#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# initcall-top.sh - boot time spent in initcalls, from a kernel log of a boot
# with "initcall_debug" (and a console/dmesg that keeps KERN_DEBUG lines).
#
#   sh initcall-top.sh LOGFILE [N]      (N slowest initcalls, default 10)
#
# Lines used (printed by init/main.c when initcall_debug is set):
#   entering initcall level: <level>
#   calling  <func>+0x0/0x60 @ 1
#   initcall <func>+0x0/0x60 returned 0 after 123 usecs
set -eu
log=$1
n=${2:-10}
awk -v n="$n" '
/entering initcall level:/ { lvl = $NF; if (!(lvl in seen)) { seen[lvl] = 1; order[++nl] = lvl }
                             next }
/initcall .* returned .* after .* usecs/ {
    for (i = 1; i <= NF; i++) {
        if ($i == "initcall") f = $(i + 1)
        if ($i == "returned") r = $(i + 1)
        if ($i == "after") us = $(i + 1)
    }
    sub(/\+0x.*/, "", f)
    l = (lvl == "" ? "(none)" : lvl)
    t[l] += us; c[l]++; tot += us; cnt++
    if (r != 0) { bad++; badl = badl sprintf("  %-40s returned %d\n", f, r) }
    printf "%d %s %s\n", us, f, l > "/dev/stderr"
}
END {
    printf "%d initcalls, %.1f ms in total\n", cnt, tot / 1000
    printf "%-10s %6s %10s\n", "LEVEL", "CALLS", "TIME (ms)"
    for (i = 1; i <= nl; i++) printf "%-10s %6d %10.1f\n", order[i], c[order[i]], t[order[i]] / 1000
    if (bad) printf "initcalls that returned an error (%d):\n%s", bad, badl
}' "$log" 2> /tmp/initcalls.$$
echo
echo "$n slowest initcalls:"
printf '%10s  %-44s %s\n' USECS FUNCTION LEVEL
sort -rn /tmp/initcalls.$$ | head -n "$n" | awk '{ printf "%10d  %-44s %s\n", $1, $2, $3 }'
rm -f /tmp/initcalls.$$
