#!/bin/sh
# userspace-leaks.sh - the same leaky program under four user-space tools.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
. "$(dirname "$0")/lib.sh"
cd /tmp
run gcc -g -O1 -o leaky "$D/userleak/leaky.c"
run gcc -g -O1 -fsanitize=address -fno-omit-frame-pointer -o leaky-asan "$D/userleak/leaky.c"

echo "== valgrind memcheck (dynamic binary instrumentation, ~20-50x slower)"
valgrind --leak-check=full --errors-for-leak-kinds=definite ./leaky 2>&1 | \
	grep -E 'definitely|indirectly|ERROR SUMMARY|at 0x|by 0x|bytes in' | head -14

echo "== AddressSanitizer + LeakSanitizer (compiler instrumentation, ~2x)"
./leaky-asan 2>&1 | grep -vE '^$' | head -16 || true

echo "== heaptrack (LD_PRELOAD malloc tracer, records every allocation)"
heaptrack -o /tmp/ht ./leaky > /dev/null 2>&1 || true
heaptrack_print -f /tmp/ht.zst 2>/dev/null | sed -n '/^MOST CALLS TO ALLOCATION/,+3p;/^PEAK MEMORY/,+3p;/^MEMORY LEAKS/,+8p;/^total memory leaked/p' | head -30

echo "== memleak-bpfcc -p PID (eBPF uprobes on malloc/free, attach to a live process)"
./leaky 90 > /dev/null &
pid=$!
sleep 1
timeout -s INT 80 memleak-bpfcc -p $pid 5 1 2>&1 | grep -vE '^$|^Attaching|WARNING' | head -16 || true
kill $pid 2>/dev/null || true; wait $pid || true
