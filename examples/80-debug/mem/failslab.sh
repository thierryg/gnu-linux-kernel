#!/bin/sh
# failslab.sh - fault injection: make kmalloc() fail on purpose to test
# a module's error paths (CONFIG_FAILSLAB, CONFIG_FAULT_INJECTION_DEBUG_FS).
# Only tasks with /proc/<pid>/make-it-fail = 1 are hit (task-filter), and
# only caches with failslab=1 (cache-filter): here kmalloc-512, the cache
# that serves memdebug_demo's kmalloc(512) calls.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
. "$(dirname "$0")/lib.sh"
F=/sys/kernel/debug/failslab
load
run ls $F
w "echo Y > $F/task-filter"
w "echo Y > $F/cache-filter"
w "echo 1 > /sys/kernel/slab/kmalloc-512/failslab"
w "echo 100 > $F/probability"
w "echo 0 > $F/interval"
w "echo 1 > $F/times"
# space: a budget of bytes allocated before failures start (3 x 512)
w "echo 1500 > $F/space"
w "echo 1 > $F/verbose"
w "echo N > $F/ignore-gfp-wait"
dmesg -C
md alloc 10
# the writer marks itself, then writes (echo is a builtin: same process)
echo "\$ sh -c 'echo 1 > /proc/self/make-it-fail; echo alloc 10 > $C'"
sh -c "echo 1 > /proc/self/make-it-fail; echo alloc 10 > $C" || \
	echo "  -> write returned an error (ENOMEM expected)"
dmesg | grep -E 'FAULT_INJECTION|memdebug_demo|^\[[ 0-9.]*\]  [a-z_]' | head -16
w "echo 0 > $F/probability"
w "echo 0 > /sys/kernel/slab/kmalloc-512/failslab"
run cat $F/times
