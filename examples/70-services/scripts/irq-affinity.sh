#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# irq-affinity.sh - show (or set) where an interrupt may be delivered.
#
#   irq-affinity.sh IRQ             show requested and effective affinity
#   irq-affinity.sh IRQ CPULIST     set it (e.g. "1" or "0-1"), then show
#   irq-affinity.sh -a              one line per device IRQ
set -eu
show() {
    d=/proc/irq/$1
    printf '%-4s %-28s affinity %-6s (mask %s) effective %-4s node %s\n' "$1" \
        "$(ls "$d" | grep -v -e '^smp_affinity' -e '^affinity_hint$' -e '^node$' \
              -e '^effective_affinity' -e '^spurious$' | tr '\n' ' ')" \
        "$(cat "$d/smp_affinity_list")" "$(cat "$d/smp_affinity")" \
        "$(cat "$d/effective_affinity_list" 2>/dev/null || echo '?')" \
        "$(cat "$d/node" 2>/dev/null || echo '?')"
}
if [ "${1:-}" = "-a" ]; then
    for d in /proc/irq/[0-9]*; do
        n=${d##*/}
        [ -n "$(ls "$d" | grep -v -e smp_ -e affinity -e node -e spurious)" ] &&
            show "$n"
    done | sort -n
    exit 0
fi
[ $# -ge 1 ] || { echo "usage: $0 IRQ [CPULIST] | -a" >&2; exit 2; }
if [ $# -ge 2 ]; then echo "$2" > "/proc/irq/$1/smp_affinity_list"; fi
show "$1"
