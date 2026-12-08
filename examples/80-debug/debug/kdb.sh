#!/bin/sh
# kdb.sh - (container side) KDB and KGDB over a serial line, with no extra
# hardware: QEMU's second UART (ttyS1) is a UNIX socket; kgdboc uses it.
# Round 1: kdb commands typed by kdb-drive.py, then "go".
# Round 2: kdb's "kgdb" command switches to the gdb protocol, and gdb
#          connects to the same serial line.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
D=$(cd "$(dirname "$0")/.." && pwd)
KDIR=${KDIR:-/opt/linux}
S=/tmp/kdb.sock
rm -f $S
vng --run "$KDIR" --cpus "${VM_CPUS:-2}" --memory "${VM_MEM:-1G}" --rwdir /work \
	--user root --append nokaslr \
	--qemu-opts="-serial unix:$S,server=on,wait=off" \
	--exec "sh $D/kdb/kdb-guest.sh" > /work/kdb-guest.out 2>&1 &
vm=$!
echo "== round 1: kdb"
timeout 90 python3 "$D/kdb/kdb-drive.py" $S "set LINES 10000" summary \
	"ps" "bt" "lsmod" "dmesg 4" "md4c4 jiffies" "rd" "go" || true
echo
echo "== round 2: kdb -> kgdb -> gdb"
timeout 60 python3 "$D/kdb/kdb-drive.py" $S "kgdb" || true
echo "\$ gdb -q -batch -x kdb/kgdb.gdb"
timeout 60 gdb -q -batch -x "$D/kdb/kgdb.gdb" 2>&1 | grep -v '^warning: Section .debug_names' || true
wait $vm || true
cat /work/kdb-guest.out
