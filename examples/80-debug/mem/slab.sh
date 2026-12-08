#!/bin/sh
# slab.sh - slab accounting: /proc/slabinfo, slabtop, SLUB's sysfs
# (/sys/kernel/slab), the allocation call sites recorded by slub_debug=U
# (/sys/kernel/debug/slab/<cache>/alloc_traces), and the leak report of kmem_cache_destroy().
# SPDX-License-Identifier: BSD-3-Clause
set -eu
. "$(dirname "$0")/lib.sh"
load
S=/sys/kernel/slab/memdebug_obj
md keep 300
run sh -c "head -2 /proc/slabinfo; grep -E '^(memdebug_obj|kmalloc-256) ' /proc/slabinfo"
echo "\$ slabtop -o -s c | head -12"
slabtop -o -s c | head -12
run ls $S
run cat $S/object_size $S/slab_size $S/objs_per_slab $S/objects $S/sanity_checks $S/red_zone $S/poison $S/store_user
run cat /sys/kernel/debug/slab/memdebug_obj/alloc_traces
md free
run cat /sys/kernel/debug/slab/memdebug_obj/free_traces
md cacheleak 7
run cat $S/objects
w "echo 1 > $S/validate"
dmesg -C
run rmmod memdebug_demo
echo "\$ dmesg   (kmem_cache_destroy() found 7 leaked objects)"
dmesg | head -30
