#!/bin/sh
# gdbstub.sh - (container side) boot the lab kernel with QEMU's gdbstub
# (vng --debug), attach gdb with the kernel's GDB scripts (lx-*), set
# breakpoints in the kernel and in a module, read variables, detach.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
D=$(cd "$(dirname "$0")/.." && pwd)
KDIR=${KDIR:-/opt/linux}
[ -e "$KDIR/vmlinux-gdb.py" ] || make -s -C "$KDIR" scripts_gdb
rm -f /work/gdb.ready /work/gdb.done
vng --run "$KDIR" --debug --cpus "${VM_CPUS:-2}" --memory "${VM_MEM:-1G}" \
	--rwdir /work --user root --exec "sh $D/gdb/gdbstub-guest.sh" \
	> /work/gdb-guest.out 2>&1 &
vm=$!
i=0; while [ ! -e /work/gdb.ready ] && [ $i -lt 200 ]; do sleep 0.3; i=$((i + 1)); done
echo "\$ gdb -q -batch -x gdb/gdbstub.gdb"
timeout 180 gdb -q -batch -x "$D/gdb/gdbstub.gdb" 2>&1 | grep -v '^warning: Section .debug_names'
touch /work/gdb.done
wait $vm || true
cat /work/gdb-guest.out
