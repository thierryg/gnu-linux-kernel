#!/bin/sh
# oneliners.sh - a few bpftrace one-liners for comparison with ftrace,
# perf and SystemTap. Part XI covers bpftrace and eBPF in depth.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
D=$(cd "$(dirname "$0")/.." && pwd)
run() { echo "\$ $*"; "$@"; }
load() { ( sleep 1; for i in $(seq 30); do cat /etc/hostname; done > /dev/null; \
	   dd if=/dev/zero of=/dev/null bs=4k count=3000 status=none ) & }
run bpftrace --version
echo "\$ bpftrace -l 'kprobe:do_sys_open*'"
bpftrace -l 'kprobe:do_sys_open*'
load
echo "\$ bpftrace -e 'tracepoint:raw_syscalls:sys_enter { @[comm] = count(); } interval:s:3 { exit(); }'"
bpftrace -e 'tracepoint:raw_syscalls:sys_enter { @[comm] = count(); } interval:s:3 { exit(); }' \
	2>&1 | grep -v '^Attaching' | sort -t: -k2 -n | tail -5
load
# filename is a user-space pointer: uptr() tells bpftrace to read user memory
echo "\$ bpftrace -e 'fentry:do_sys_openat2 /comm == \"cat\"/ { @[str(uptr(args.filename))] = count(); } interval:s:3 { exit(); }'"
bpftrace -e 'fentry:do_sys_openat2 /comm == "cat"/ { @[str(uptr(args.filename))] = count(); } interval:s:3 { exit(); }' \
	2>&1 | grep -v '^Attaching'
load
run bpftrace "$D/bpftrace/vfs_read_lat.bt"
