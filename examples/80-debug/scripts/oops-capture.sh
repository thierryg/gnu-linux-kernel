#!/bin/sh
# oops-capture.sh - trigger WARN, UBSAN, KFENCE, NULL-dereference and BUG()
# reports with oops_demo.ko and save the kernel log for offline decoding.
# The machine survives: panic_on_oops=0, the oops kills the writing task.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
D=$(dirname "$0")/..
OUT=${1:-/work/oops-dmesg.txt}
T=/sys/kernel/debug/oops_demo/trigger
run() { echo "\$ $*"; "$@"; }
w() { echo "\$ $*"; sh -c "$*"; }
dmesg -C
run cat /proc/sys/kernel/panic_on_oops /proc/sys/kernel/panic_on_warn
run cat /proc/sys/kernel/tainted
run insmod "$D/oops_demo/oops_demo.ko"
for c in warn once once ubsan kfence null bug; do
	echo "\$ echo $c > $T"
	# a subshell: the oops kills it (SIGKILL / SIGSEGV), not this script
	sh -c "echo $c > $T" || echo "  -> writer died, exit status $?"
	sleep 0.2
done
run sh "$D/scripts/taint.sh"
dmesg > "$OUT"
echo "saved $(wc -l < "$OUT") lines of kernel log"
# rmmod still works: debugfs_create_file_unsafe() keeps no reference
run rmmod oops_demo
