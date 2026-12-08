#!/bin/sh
# stap.sh - SystemTap on the lab kernel. The classic runtime translates each
# script to C, compiles it into a kernel module against
# /lib/modules/$(uname -r)/build, loads it with staprun and unloads it.
# Two versions are installed in the lab image:
#   /usr/bin/stap        Debian 13's 5.1, older than kernel 7.x: pass 4 fails
#   /usr/local/bin/stap  5.6 built from source (lab/Dockerfile), with two
#                        small fixes for 7.3 (see the Dockerfile)
# Parsing the kernel's DWARF over the VM's 9p root is slow: the first script
# that needs it spends minutes in pass 2.
# SPDX-License-Identifier: BSD-3-Clause
set -u
D=$(cd "$(dirname "$0")/.." && pwd)
cd /tmp
export HOME=/tmp		# stap's cache directory (~/.systemtap)
HELLO='probe begin { printf("hello from pid %d\n", pid()) exit() }'

echo "== Debian's SystemTap 5.1"
echo "\$ /usr/bin/stap -V"
/usr/bin/stap -V 2>&1 | grep -E 'version|tested'
printf '%s\n' "\$ /usr/bin/stap -e '$HELLO'"
timeout 600 /usr/bin/stap -e "$HELLO" 2>&1 | grep -E 'fatal error|failed' | head -3

echo "== SystemTap 5.6 (/usr/local/bin first in PATH)"
PATH=/usr/local/bin:$PATH
echo "\$ stap -V"
stap -V 2>&1 | grep -E 'version|tested'
printf '%s\n' "\$ stap -v -e '$HELLO'"
timeout 600 stap -v -e "$HELLO" 2>&1 | grep -vE 'outside tested range' | cut -c1-120
printf '%s\n' "\$ stap -p3 -e '$HELLO' | grep -A12 '^static void probe_'   (pass 3: the C)"
timeout 600 stap -p3 -e "$HELLO" 2>/dev/null | grep -m1 -A12 '^static void probe_' | cut -c1-110

# a workload that runs until the scripts are done
rm -f /tmp/stap.stop
( while [ ! -e /tmp/stap.stop ]; do cat /etc/hostname > /dev/null; sleep 0.05; done ) &
echo "\$ stap syscalls.stp"
timeout 900 stap "$D/stap/syscalls.stp" 2>&1 | grep -vE 'outside tested range'
echo "\$ stap vfs_read_lat.stp cat"
timeout 600 stap "$D/stap/vfs_read_lat.stp" cat 2>&1 | grep -vE 'outside tested range'
insmod "$D/tev_demo/tev_demo.ko"
echo "\$ stap module.stp \$D/tev_demo/tev_demo.ko   # loaded from /work, not /lib/modules"
timeout 600 stap "$D/stap/module.stp" "$D/tev_demo/tev_demo.ko" 2>&1 | grep -vE 'outside tested range'
rmmod tev_demo

echo "== the BPF back end (stapbpf): no kernel module, restricted language"
BPF='global n probe kernel.function("vfs_read") { n++ } probe timer.s(1) { printf("vfs_read: %d calls in 1 s\n", n) exit() }'
printf '%s\n' "\$ stap --runtime=bpf -e '$BPF'"
timeout 600 stap --runtime=bpf -e "$BPF" 2>&1 | grep -vE 'outside tested range|symbol table missing'
touch /tmp/stap.stop; wait
exit 0
