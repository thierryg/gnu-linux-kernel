#!/bin/sh
# kdump-analyze.sh - (container side) post-mortem analysis of the vmcore
# saved by the capture kernel: the panicking task and its stack, with drgn.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
V=${1:-/work/kdump.vmcore}
KDIR=${KDIR:-/opt/linux}
DRGN=$(command -v drgn || echo /opt/venv/bin/drgn)
[ -s "$V" ] || { echo "no $V"; exit 0; }
echo "\$ drgn -c $V -s vmlinux -e '...panic_task...'"
"$DRGN" -c "$V" -s "$KDIR/vmlinux" -e '
from drgn.helpers.linux.panic import panic_task, panic_message
t = panic_task(prog)
print("panic message:", panic_message(prog))
print("crashed task :", t.comm.string_().decode(), "pid", int(t.pid))
print(prog.crashed_thread().stack_trace())
' 2>&1 | head -24
rm -f "$V"
