#!/bin/sh
# gdbstub-guest.sh - guest side of the gdbstub session: load a module, say
# "ready", and keep opening files until the debugger is done.
# SPDX-License-Identifier: BSD-3-Clause
D=$(cd "$(dirname "$0")/.." && pwd)
insmod "$D/tev_demo/tev_demo.ko"
rm -f /work/gdb.done; touch /work/gdb.ready
i=0
while [ ! -e /work/gdb.done ] && [ $i -lt 900 ]; do
	cat /etc/hostname > /dev/null; sleep 0.1; i=$((i + 1))
done
rmmod tev_demo
echo "guest: debugger finished after $i loops"
