#!/bin/sh
# damon.sh - DAMON (Data Access MONitor, 5.15+): which memory regions of a
# process are hot, sampled with Accessed bits at bounded overhead.
# damo is DAMON's user-space tool (pip install damo): start monitoring a
# PID, take live snapshots through /sys/kernel/mm/damon, stop.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
run() { echo "\$ $*"; "$@"; }
cd /tmp
export HOME=/tmp		# damo caches system information in ~/.damo.sysinfo
run ls /sys/kernel/mm/damon/admin/kdamonds
DAMO=$(command -v damo || echo /opt/venv/bin/damo)
echo "\$ damo version"; "$DAMO" version
# DAMON_STAT (6.17) monitors the whole system from boot when built in:
# read its estimates, then turn it off, because it holds the kdamond that
# damo would use (damo would otherwise ask, interactively, to stop it).
S=/sys/module/damon_stat/parameters
if [ -d $S ]; then
	echo "-- DAMON_STAT: a system-wide access estimate, as module parameters"
	for f in enabled estimated_memory_bandwidth memory_idle_ms_percentiles; do
		printf '%s: %s\n' $f "$(cut -c1-90 $S/$f)"
	done
	run sh -c "echo N > $S/enabled"
fi
# a workload: stress-ng keeps rewriting a 64 MiB buffer (hot)
stress-ng --vm 1 --vm-bytes 64M --vm-keep --vm-method ror --timeout 25s > /dev/null 2>&1 &
sleep 2
pid=$(pgrep -n stress-ng-vm || pgrep -n stress-ng)
echo "\$ damo start $pid"
"$DAMO" start "$pid" 2>&1 | tail -2 || true
sleep 8
echo "\$ damo report access --style temperature-sz-hist"
"$DAMO" report access --style temperature-sz-hist 2>&1 | head -14 || true
echo "\$ damo stop"
"$DAMO" stop 2>&1 | tail -2 || true
wait || true
