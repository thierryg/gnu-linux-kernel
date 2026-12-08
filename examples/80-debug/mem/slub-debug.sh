#!/bin/sh
# slub-debug.sh - SLUB debugging (slub_debug=FZPU): red zones catch writes
# past the requested size, poisoning catches writes after free.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
. "$(dirname "$0")/lib.sh"
run grep -ow 'slub_debug[^ ]*' /proc/cmdline
load
dmesg -C
md redzone
dmesg | sed -n '1,40p'
dmesg -C
md poison
w "echo 1 > /sys/kernel/slab/kmalloc-64/validate"
dmesg | sed -n '1,32p'
