#!/bin/sh
# drgn-live.sh - drgn on the running kernel (/proc/kcore + vmlinux DWARF):
# a Python REPL/script API that understands kernel types and helpers.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
D=$(cd "$(dirname "$0")/.." && pwd)
DRGN=$(command -v drgn || echo /opt/venv/bin/drgn)
run() { echo "\$ $*"; "$@"; }
insmod "$D/memdebug_demo/memdebug_demo.ko"
echo "keep 12" > /sys/kernel/debug/memdebug_demo/cmd
sleep 60 & pid=$!
run "$DRGN" -k -s /opt/linux/vmlinux -s "$D/memdebug_demo/memdebug_demo.ko" \
	"$D/debug/drgn_demo.py" $pid || echo "(drgn exit status $?)"
kill $pid; wait $pid 2>/dev/null || true
rmmod memdebug_demo
