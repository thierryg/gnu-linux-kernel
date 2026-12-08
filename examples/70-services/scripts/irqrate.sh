#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# irqrate.sh - interrupts per IRQ and per CPU over an interval: the deltas of
# two /proc/interrupts snapshots, busiest first, with the rate per second.
#
#   irqrate.sh [SECONDS]            sample during SECONDS (default 1)
#   irqrate.sh -- COMMAND [ARG...]  sample while COMMAND runs
set -eu
snap() {
    # one line per row: key count_cpu0 ... count_cpuN-1 | description
    awk 'NR == 1 { ncpu = NF; next }
         { key = $1; sub(":", "", key); line = key
           for (i = 2; i <= ncpu + 1 && $i ~ /^[0-9]+$/; i++) line = line " " $i
           desc = ""; for (j = i; j <= NF; j++) desc = desc " " $j
           print line " |" desc }' /proc/interrupts
}
now() { awk '{ print $1 }' /proc/uptime; }

tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
snap > "$tmp/a"; t0=$(now)
if [ "${1:-}" = "--" ]; then shift; "$@" >/dev/null; else sleep "${1:-1}"; fi
snap > "$tmp/b"; t1=$(now)

ncpu=$(awk 'NR == 1 { print NF }' /proc/interrupts)
awk -v ncpu="$ncpu" -v dt="$(echo "$t1 $t0" | awk '{ print $1 - $2 }')" '
    function hdr(  i) {
        printf "%-5s", "IRQ"; for (i = 0; i < ncpu; i++) printf " %9s", "CPU" i
        printf " %9s %9s  %s\n", "total", "per_sec", "source" }
    FNR == NR { split($0, p, "|"); n = split(p[1], f, " ")
                for (i = 2; i <= n; i++) a[f[1], i] = f[i]; next }
    { split($0, p, "|"); n = split(p[1], f, " "); tot = 0; row = sprintf("%-5s", f[1])
      for (i = 2; i <= n; i++) {
          d = f[i] - a[f[1], i]; tot += d; row = row sprintf(" %9d", d) }
      for (; i <= ncpu + 1; i++) row = row sprintf(" %9s", "")
      if (tot > 0) printf "%d\t%s %9d %9.0f %s\n", tot, row, tot, tot / dt, p[2] }
    END { }
    BEGIN { hdr() }' "$tmp/a" "$tmp/b" > "$tmp/out"
head -1 "$tmp/out"
tail -n +2 "$tmp/out" | sort -t "$(printf '\t')" -k1,1nr | cut -f2-
echo "(interval $(echo "$t1 $t0" | awk '{ printf "%.2f", $1 - $2 }') s)"
