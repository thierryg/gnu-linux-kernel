#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# modinspect.sh - everything the kernel and kmod know about a module:
# modinfo fields, state, reference count, holders, taint, parameters
# with their current values, and section addresses.
#
#   modinspect.sh MODULE_NAME [FILE.ko]   (FILE.ko: for modinfo, when the
#                                          module is not under /lib/modules)
set -eu
m=${1:?usage: modinspect.sh MODULE [FILE.ko]}
ko=${2:-$m}
m=$(echo "$m" | tr - _)		# sysfs always uses underscores
s=/sys/module/$m

echo "== modinfo"
modinfo "$ko" 2>/dev/null | grep -Ev '^(sig_|signer|parm:)' || echo "(not found by modinfo)"
[ -d "$s" ] || { echo "$m is not loaded"; exit 0; }

echo "== state"
for f in initstate refcnt taint coresize initsize srcversion version; do
	[ -r "$s/$f" ] && printf '%-10s %s\n' "$f" "$(cat "$s/$f")"
done
printf '%-10s %s\n' holders "$(ls "$s/holders" 2>/dev/null | tr '\n' ' ')"
grep "^$m " /proc/modules | awk '{printf "%-10s size=%s used=%s by=%s state=%s\n", "procfs", $2, $3, $4, $5}'

if [ -d "$s/parameters" ]; then
	echo "== parameters (/sys/module/$m/parameters)"
	for p in "$s"/parameters/*; do
		[ -e "$p" ] || continue
		perm=$(stat -c %a "$p")
		val=$(cat "$p" 2>/dev/null || echo '(write-only)')
		printf '%-14s %4s  %s\n' "$(basename "$p")" "$perm" "$val"
	done
fi

echo "== sections (root only: addresses are hidden otherwise)"
for sec in .text .data .rodata .bss; do
	[ -r "$s/sections/$sec" ] && printf '%-8s %s\n' "$sec" "$(cat "$s/sections/$sec")"
done
exit 0
