#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# init.sh - the /init of the demo initramfs (busybox). The kernel runs it as
# PID 1 (rdinit=/init is the default for an initramfs); it shows what the
# kernel handed over, dumps the kernel log, and powers the machine off.
# PID 1 must never exit: if it did, the kernel would panic
# ("Attempted to kill init!").
export PATH=/bin:/sbin
mount -t proc proc /proc
mount -t sysfs sysfs /sys
mount -t devtmpfs devtmpfs /dev   # CONFIG_DEVTMPFS_MOUNT does not apply to initramfs
echo "=== /init: PID $$, argv: $0 $*"
if [ "${INITMODE:-}" = short ]; then     # set by "INITMODE=short" on the cmdline
    echo "=== /proc/cmdline: $(cat /proc/cmdline)"
    ls /proc/bootconfig 2>&1
    poweroff -f
fi
echo "=== environment from the kernel:"
env | sort
echo "=== /proc/cmdline:"
cat /proc/cmdline
echo "=== cmdline-decode.sh:"
sh /bin/cmdline-decode.sh
echo "=== early archive marker: $(cat /etc/early-marker 2>&1)"
echo "=== root file system:"
grep -E '^(rootfs|none) / ' /proc/mounts || head -n 1 /proc/mounts
echo "=== kernel $(uname -r), uptime $(cut -d' ' -f1 /proc/uptime) s, taint $(cat /proc/sys/kernel/tainted)"
echo "=== built-in parameters set from the command line:"
for p in /sys/module/printk/parameters/time /sys/module/kernel/parameters/initcall_debug \
         /sys/module/kernel/parameters/panic; do
    [ -r "$p" ] && echo "$p = $(cat "$p")"
done
echo "=== DMESG BEGIN"
dmesg
echo "=== DMESG END"
echo "=== /init: powering off"
poweroff -f
