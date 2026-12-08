#!/bin/sh
# kdump-capture.sh - runs in the capture kernel after the crash: the old
# kernel's memory is /proc/vmcore (an ELF core, read through the
# elfcorehdr= the crashed kernel passed). Show the log, save the dump.
# SPDX-License-Identifier: BSD-3-Clause
D=$(cd "$(dirname "$0")/.." && pwd)
echo "== capture kernel: $(uname -r), cmdline has:"
tr ' ' '\n' < /proc/cmdline | grep -E 'elfcorehdr|reset_devices|nr_cpus'
ls -l /proc/vmcore
echo "\$ vmcore-dmesg /proc/vmcore | tail -12"
vmcore-dmesg /proc/vmcore 2>/dev/null | grep -A12 'sysrq: Trigger a crash' | cut -c1-110 | head -12
# Save the dump where the analysis machine can read it (here /work, shared
# with the container); makedumpfile -d 31 would drop free/cache/user pages
# and compress, but it is not packaged in the lab image: plain cp.
echo "\$ cp /proc/vmcore /work/kdump.vmcore"
cp /proc/vmcore /work/kdump.vmcore && sync
ls -l /work/kdump.vmcore | awk '{print $5, $9}'
