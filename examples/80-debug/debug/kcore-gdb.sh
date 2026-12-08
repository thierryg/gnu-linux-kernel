#!/bin/sh
# kcore-gdb.sh - read-only gdb on the live kernel through /proc/kcore
# (an ELF core file of kernel memory). With KASLR the symbols of vmlinux
# must be relocated by the random offset: _text in /proc/kallsyms minus
# _text in vmlinux.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
V=${1:-/opt/linux/vmlinux}
run() { echo "\$ $*"; "$@"; }
w() { echo "\$ $*"; sh -c "$*"; }
w "grep -w _text /proc/kallsyms"
w "nm $V | grep -w _text"
live=$(awk '$3 == "_text" { print $1 }' /proc/kallsyms)
link=$(nm "$V" | awk '$3 == "_text" { print $1 }')
# (64-bit unsigned arithmetic: sh would overflow, use python)
off=$(python3 -c "print(hex(0x$live - 0x$link))")
echo "KASLR offset = $off"
echo "-- without the offset, gdb reads the wrong addresses:"
gdb -q -batch -ex "p jiffies_64" "$V" /proc/kcore 2>&1 | grep -v '^warning\|^\[' | tail -1
echo "-- with symbol-file -o OFFSET:"
echo "\$ gdb -q -batch -ex 'symbol-file -o $off $V' -ex 'core-file /proc/kcore' ..."
gdb -q -batch -ex "symbol-file -o $off $V" -ex "core-file /proc/kcore" \
	-ex "p jiffies_64" -ex "p loops_per_jiffy" -ex "p init_uts_ns.name.release" \
	-ex "p (char *)saved_command_line" -ex "shell sleep 1" -ex "core-file /proc/kcore" \
	-ex "p jiffies_64" -ex "p init_task.comm" 2>&1 | grep -E '^\$'
