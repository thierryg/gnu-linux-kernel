#!/bin/sh
# debug-misc.sh - refcount_t saturation and debug objects (DEBUG_OBJECTS).
# SPDX-License-Identifier: BSD-3-Clause
set -eu
. "$(dirname "$0")/lib.sh"
load
dmesg -C
md refcount
dmesg | grep -E 'refcount_t|WARNING|memdebug_demo|^\[[ 0-9.]*\]  [a-z_]' | head -14
dmesg -C
md odebug
dmesg | grep -E 'ODEBUG|WARNING|^\[[ 0-9.]*\]  [a-z_]' | head -12
run cat /sys/kernel/debug/debug_objects/stats
