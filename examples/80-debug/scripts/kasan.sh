#!/bin/sh
# kasan.sh - KASAN reports for a slab out-of-bounds write, a use-after-free
# and a global out-of-bounds read (run in the /opt/linux-kasan kernel,
# booted with kasan_multi_shot so that every report is printed).
# SPDX-License-Identifier: BSD-3-Clause
set -eu
D=$(dirname "$0")/..
run() { echo "\$ $*"; "$@"; }
w() { echo "\$ $*"; sh -c "$*"; }
run uname -r
run grep -ow 'kasan_multi_shot' /proc/cmdline
dmesg -C
run insmod "$D/kasan_demo/kasan_demo.ko"
for c in oob uaf global; do
	w "echo $c > /sys/kernel/debug/kasan_demo/trigger"
done
run rmmod kasan_demo
run dmesg
