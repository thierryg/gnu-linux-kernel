#!/bin/busybox sh
# SPDX-License-Identifier: BSD-3-Clause
# /init of the busybox initramfs used to boot the tiny kernel (boot-tiny.sh).
/bin/busybox mount -t proc proc /proc
echo "--- init: $(/bin/busybox uname -r)"
/bin/busybox cat /proc/version
/bin/busybox cat /proc/kdemo
/bin/busybox cat /proc/kdemo
/bin/busybox zcat /proc/config.gz | /bin/busybox grep KDEMO
/bin/busybox reboot -f
