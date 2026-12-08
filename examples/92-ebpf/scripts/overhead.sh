#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# overhead.sh BENCH - what does a probe on a hot path cost?
# Runs BENCH (1-byte read() loop on /dev/zero) with no probe, then with the same
# counting program attached in different ways to the read path. The difference with
# the baseline is the per-event cost of the probe (+ the map update).
set -u
B=$1
run() {
	label=$1; shift
	if [ $# -eq 0 ]; then
		printf '%-42s %s\n' "$label" "$($B)"
		return
	fi
	bpftrace -e "$1 { @[comm] = count(); }" > /tmp/oh.out 2>&1 &
	bp=$!
	i=0
	until grep -q Attaching /tmp/oh.out || [ $i -gt 300 ]; do
		sleep 0.1
		i=$((i + 1))
	done
	sleep 0.5
	printf '%-42s %s\n' "$label" "$($B)"
	kill -INT $bp; wait $bp 2>/dev/null
}
run "baseline (no probe)"
run "tracepoint:syscalls:sys_enter_read" tracepoint:syscalls:sys_enter_read
run "tracepoint:raw_syscalls:sys_enter" tracepoint:raw_syscalls:sys_enter
run "fentry:vfs_read" fentry:vfs_read
run "kprobe:vfs_read" kprobe:vfs_read
run "kretprobe:vfs_read" kretprobe:vfs_read
run "kprobe:vfs_read with predicate never true" 'kprobe:vfs_read /pid == 1/'
run "uprobe:libc read() (user-space probe)" uprobe:/lib/x86_64-linux-gnu/libc.so.6:read
run "baseline again"
