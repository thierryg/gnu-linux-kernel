#!/bin/sh
# allocinfo.sh - memory allocation profiling (CONFIG_MEM_ALLOC_PROFILING,
# 6.10+): bytes and calls outstanding per allocation call site, always
# on, cheap. Find a leak by the call site that keeps growing.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
. "$(dirname "$0")/lib.sh"
run sysctl vm.mem_profiling
w "sysctl -w vm.mem_profiling=1" || true
run head -4 /proc/allocinfo
echo "-- the 8 largest call sites"
echo "\$ sort -g /proc/allocinfo | tail -8"
sort -g /proc/allocinfo | tail -8
load
grep memdebug /proc/allocinfo > /tmp/a0 || true
md leak 2000
md keep 500
echo "\$ grep memdebug_demo /proc/allocinfo"
grep memdebug_demo /proc/allocinfo || true
md leak 1000
echo "-- diff against the previous snapshot: growth points at the leak"
grep memdebug /proc/allocinfo > /tmp/a1 || true
cat /tmp/a1
md free
echo "\$ grep memdebug_demo /proc/allocinfo   (after free: only the leak remains)"
grep memdebug_demo /proc/allocinfo || true
