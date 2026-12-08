#!/bin/sh
# taint.sh - decode /proc/sys/kernel/tainted (or a number given as $1)
# into the letters printed in "Tainted:" lines (kernel/panic.c taint_flags).
# SPDX-License-Identifier: BSD-3-Clause
set -eu
t=${1:-$(cat /proc/sys/kernel/tainted)}
echo "tainted = $t"
[ "$t" -eq 0 ] && { echo "  not tainted"; exit 0; }
bit=0
for e in "P proprietary module loaded" "F module force-loaded" \
	 "S CPU out of spec / SMP unsafe" "R module force-unloaded" \
	 "M machine check exception" "B bad page referenced" \
	 "U taint requested by user space" "D kernel died (oops or BUG)" \
	 "A ACPI table overridden" "W kernel issued a warning" \
	 "C staging driver loaded" "I firmware bug workaround" \
	 "O out-of-tree module loaded" "E unsigned module loaded" \
	 "L soft lockup occurred" "K kernel live-patched" \
	 "X auxiliary (distribution) taint" "T built with struct randomization" \
	 "N in-kernel test (KUnit) run" "J fwctl misuse"; do
	if [ $(( (t >> bit) & 1 )) -eq 1 ]; then
		printf '  bit %2d  %s\n' "$bit" "$e"
	fi
	bit=$((bit + 1))
done
