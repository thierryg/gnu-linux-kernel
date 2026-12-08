#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# softirq-watch.sh - softirqs raised per CPU over an interval (deltas of
# /proc/softirqs), plus the CPU time the ksoftirqd threads used meanwhile.
#
#   softirq-watch.sh [SECONDS]            default 1
#   softirq-watch.sh -- COMMAND [ARG...]  sample while COMMAND runs
set -eu
ksoft() { for p in $(pgrep '^ksoftirqd/'); do
              printf '%s %s\n' "$(cat /proc/$p/comm)" \
                  "$(awk '{ print $14 + $15 }' /proc/$p/stat)"
          done; }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
cat /proc/softirqs > "$tmp/a"; ksoft > "$tmp/ka"
if [ "${1:-}" = "--" ]; then shift; "$@" >/dev/null; else sleep "${1:-1}"; fi
cat /proc/softirqs > "$tmp/b"; ksoft > "$tmp/kb"
awk 'FNR == 1 { if (FNR == NR) { n = NF; printf "%-9s", "softirq"
                                  for (i = 1; i <= n; i++) printf " %8s", $i; print "" }
                next }
     FNR == NR { for (i = 2; i <= NF; i++) a[$1, i] = $i; next }
     { printf "%-9s", $1
       for (i = 2; i <= NF; i++) printf " %8d", $i - a[$1, i]; print "" }' \
    "$tmp/a" "$tmp/b"
join "$tmp/ka" "$tmp/kb" | awk '{ printf "%s used %d clock ticks\n", $1, $3 - $2 }'
