#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# in-vm.sh SCRIPT - run one demo script inside the VM, then report kernel
# warnings (lockdep, WARN_ON, BUG, KASAN/UBSAN) that it may have caused.
set -u
. "$(dirname "$0")/lib.sh"
printf '(guest: %s, %s CPUs)\n' "$(uname -r)" "$(nproc)"
sh "$D/scripts/$1.sh"
echo
if dmesg | grep -E "WARNING:|BUG:|possible .*lock|UBSAN|KASAN|Call Trace" >/tmp/w.txt; then
	echo "kernel warnings after $1:"
	cat /tmp/w.txt
else
	echo "dmesg: no warnings after $1"
fi
