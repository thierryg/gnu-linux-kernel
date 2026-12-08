#!/bin/sh
# kmemleak.sh - find a module's leaks with kmemleak: scan, report with the
# allocation backtrace, clear, false positives and kmemleak_not_leak().
# Boot with kmemleak=on (CONFIG_DEBUG_KMEMLEAK_DEFAULT_OFF=y here).
# SPDX-License-Identifier: BSD-3-Clause
set -eu
. "$(dirname "$0")/lib.sh"
K=/sys/kernel/debug/kmemleak
run grep -ow 'kmemleak[^ ]*' /proc/cmdline
# forget what was found during boot, so the report shows only our leaks
w "echo scan > $K"; w "echo clear > $K"
load
md leak 3
md hidden
md notleak
# a block is reported only if it is older than 5 s and stayed
# unreferenced during two scans (avoids transient false positives)
sleep 6
w "echo scan > $K"; sleep 1; w "echo scan > $K"
echo "\$ cat $K"
cat $K | sed -n '1,40p'
echo "\$ grep -c unreferenced $K"
grep -c unreferenced $K || true
echo "-- one record in detail: dump=<address>"
addr=$(grep -m1 -o 'unreferenced object 0x[0-9a-f]*' $K | awk '{print $3}')
w "echo dump=$addr > $K"
dmesg | grep -A12 'kmemleak: Object' | head -14
w "echo clear > $K"
run cat $K
echo "-- kmemleak's own knobs"
run sh -c "cat /sys/module/kmemleak/parameters/* 2>/dev/null || true"
