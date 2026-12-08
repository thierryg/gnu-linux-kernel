#!/bin/sh
# pagealloc.sh - DEBUG_PAGEALLOC: freed pages are unmapped from the kernel
# direct map, so a use-after-free of a page faults at once (an oops).
# SPDX-License-Identifier: BSD-3-Clause
set -eu
. "$(dirname "$0")/lib.sh"
run grep -ow 'debug_pagealloc[^ ]*' /proc/cmdline
load
dmesg -C
md pageuaf
dmesg | grep -E 'BUG:|#PF|Oops|RIP: 0010|memdebug_demo|^\[[ 0-9.]*\]  [a-z_]' | head -14
