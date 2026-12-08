#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# taint.sh - decode /proc/sys/kernel/tainted (bit numbers and letters from
# include/linux/panic.h and kernel/panic.c, kernel 7.3) and list the
# modules that carry a taint flag.
set -eu
t=$(cat /proc/sys/kernel/tainted)
echo "tainted = $t"
i=0
for desc in \
	"P proprietary module loaded" \
	"F module force-loaded" \
	"S CPU out of spec / SMP unsafe" \
	"R module force-unloaded" \
	"M machine check" \
	"B bad page" \
	"U taint requested by user space" \
	"D kernel died (oops/BUG)" \
	"A ACPI table overridden" \
	"W warning issued" \
	"C staging driver loaded" \
	"I firmware workaround" \
	"O out-of-tree module loaded" \
	"E unsigned module loaded" \
	"L soft lockup" \
	"K live patched" \
	"X auxiliary (distribution-defined)" \
	"T randstruct plugin build" \
	"N test module loaded (KUnit...)" \
	"J fwctl mutating command used"; do
	if [ $(( (t >> i) & 1 )) -eq 1 ]; then
		printf '  bit %2d  %s\n' "$i" "$desc"
	fi
	i=$((i + 1))
done
echo "per-module taint (/sys/module/*/taint):"
for f in /sys/module/*/taint; do	# only loadable modules have one
	[ -e "$f" ] || continue
	v=$(cat "$f")
	[ -n "$v" ] && printf '  %-20s %s\n' "$(basename "$(dirname "$f")")" "$v"
done
exit 0
