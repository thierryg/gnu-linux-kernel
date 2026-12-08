#!/bin/sh
# decode-oops.sh - turn a saved kernel log with an oops into source lines.
#   decode-oops.sh LOGFILE [KDIR] [MODULE_DIR]
# Uses the tools of the kernel tree that built the running kernel:
#   scripts/decode_stacktrace.sh  every "func+0xoff/0xsize" -> file:line
#   scripts/decodecode            the "Code:" bytes -> disassembly
#   scripts/faddr2line            one address -> file:line (inlines too)
#   gdb "list *(func+0xoff)"      the source around it
# ksymoops (2.4) is obsolete: since 2.6 the kernel symbolizes its own
# traces with kallsyms; only file:line needs the unstripped vmlinux/.ko.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
LOG=$1
KDIR=${2:-/opt/linux}
MODDIR=${3:-$(dirname "$0")/..}

# Keep the first oops: from "BUG:" to the end of its first trace.
sed -n '/BUG: kernel NULL pointer/,/---\[ end trace/p' "$LOG" > /tmp/oops.txt
echo "== the oops ($(wc -l < /tmp/oops.txt) lines), header and trace:"
grep -E 'BUG:|#PF|Oops:|RIP: 0010|Call Trace|^\[[ 0-9.]*\]  [a-z_?]|Modules linked' \
	/tmp/oops.txt | head -16

echo
echo "== scripts/decode_stacktrace.sh vmlinux $KDIR $MODDIR"
"$KDIR/scripts/decode_stacktrace.sh" "$KDIR/vmlinux" "$KDIR" "$MODDIR" \
	< /tmp/oops.txt 2>&1 | grep -E 'RIP: 0010|^\[[ 0-9.]*\]  [a-z_?]' | head -12

echo
echo "== scripts/decodecode (the Code: line, <..> marks the faulting instruction)"
grep -m1 'Code:' /tmp/oops.txt | "$KDIR/scripts/decodecode" 2>&1 | \
	sed -n '/Code starting with the faulting/,$p' | head -8

rip=$(grep -m1 -o 'RIP: 0010:[^ ]*' /tmp/oops.txt | cut -d: -f3)
ko=$(find "$MODDIR" -name oops_demo.ko | head -1)
echo
echo "== scripts/faddr2line $ko $rip"
"$KDIR/scripts/faddr2line" "$ko" "$rip"
echo
echo "== gdb -batch -ex 'list *(${rip%%/*})' oops_demo.ko"
gdb -q -batch -ex "list *(${rip%%/*})" "$ko" 2>&1 | grep -v '^warning'
echo
echo "== a vmlinux frame: scripts/faddr2line vmlinux vfs_write+0xde/0x5b0"
"$KDIR/scripts/faddr2line" "$KDIR/vmlinux" vfs_write+0xde/0x5b0
