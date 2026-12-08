#!/bin/sh
# readprofile.sh - the original kernel profiler, still in 7.3: boot with
# profile=2 (sample the kernel PC every timer tick into /proc/profile,
# 2^2-byte buckets); readprofile maps buckets to System.map symbols.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
run() { echo "\$ $*"; "$@"; }
w() { echo "\$ $*"; sh -c "$*"; }
run grep -ow 'profile=[^ ]*' /proc/cmdline
run ls -l /proc/profile
readprofile -r
dd if=/dev/urandom of=/dev/null bs=64k count=4000 status=none
# System.map: the link-time addresses; KASLR shifts them, so build a
# map from /proc/kallsyms of the running kernel instead
awk '$2 ~ /[tTwW]/' /proc/kallsyms > /tmp/System.map
echo "\$ readprofile -m System.map | sort -nr | head -10"
readprofile -m /tmp/System.map | sort -nr | head -10
