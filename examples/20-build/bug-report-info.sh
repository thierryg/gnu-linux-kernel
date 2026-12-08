#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# bug-report-info.sh KDIR - collect the facts every kernel bug report needs
# (Documentation/admin-guide/reporting-issues.rst): exact version, taint
# flags decoded, command line, last warnings, loaded out-of-tree modules.
set -eu
k=$1
echo "# uname -a"; uname -a
echo "# cat /proc/version"; cat /proc/version
echo "# cat /proc/sys/kernel/tainted"; cat /proc/sys/kernel/tainted
echo "# sh tools/debugging/kernel-chktaint"
sh "$k/tools/debugging/kernel-chktaint" 2>&1 | grep -v '^$' | grep -v \
	'For a more detailed'
echo "# modules with taint flags (/sys/module/*/taint)"
for m in /sys/module/*/taint; do
	[ -e "$m" ] || continue
	t=$(cat "$m"); [ -n "$t" ] && echo "$(basename "$(dirname "$m")"): $t"
done
echo "# dmesg --level=emerg,alert,crit,err,warn | tail -n 5"
dmesg --level=emerg,alert,crit,err,warn | tail -n 5 | sed 's/^\[ *[0-9.]*\] //'
echo "# grep -E '^(ID|VERSION_ID)=' /etc/os-release"
grep -E '^(ID|VERSION_ID)=' /etc/os-release
echo "# awk -f scripts/ver_linux | head -n 12   (an awk script, not sh)"
awk -f "$k/scripts/ver_linux" 2>/dev/null | grep -v '^$' | head -n 12
