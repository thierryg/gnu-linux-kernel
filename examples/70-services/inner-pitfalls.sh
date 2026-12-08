#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# inner-pitfalls.sh - runs inside the lab VM (see run.sh): three deliberate
# mistakes and what the 7.3 kernel says about them.
set -u
cd "$(dirname "$0")" || exit 1
x() { printf '$ %s\n' "$*"; sh -c "$*" 2>&1; }
dmesg -n 1
strip() { sed 's/^\[[ 0-9.]*\] //'; }

echo "### pitfall 1: AB-BA lock order, reported by lockdep"
dmesg -C
x insmod lockdep_abba/abba.ko
x rmmod abba
dmesg | strip | sed -n '/=====/,/abba: reporter/p' | grep -v 'abba: reporter'
x "dmesg | grep -E 'abba:' | sed 's/^\[[ 0-9.]*\] //'"
x "grep -E 'debug_locks|lock-classes' /proc/lockdep_stats"

echo "### pitfall 2: workqueue without WQ_PERCPU or WQ_UNBOUND"
dmesg -C
x insmod deferred/deferred_demo.ko legacy_flags=1
x rmmod deferred_demo
dmesg | strip | grep -E -A3 'workqueue: svc_legacy|WARNING: kernel/workqueue' | head -8

echo "### pitfall 3: streaming DMA beyond a 28-bit device's reach"
dmesg -C
x insmod edu_svc/edu_svc.ko gfp_dma=0
x rmmod edu_svc
dmesg | strip | grep -E 'edu_svc|WARNING|dma_direct' | grep -v -E '^ ' | head -12
x 'ls -A /sys/kernel/debug/swiotlb | wc -l'
