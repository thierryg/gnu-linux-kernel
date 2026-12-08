#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# qemu-boot.sh - boot a kernel and an initramfs directly with QEMU (no
# firmware boot loader: QEMU's built-in loader implements the x86 boot
# protocol, fills the setup header and jumps to the kernel), serial console
# on stdout, and exit when the guest powers off or reboots.
#
#   sh qemu-boot.sh KERNEL INITRD "COMMAND LINE" LOGFILE
set -eu
kernel=$1; initrd=$2; append=$3; log=$4
accel="-machine accel=tcg"
[ -w /dev/kvm ] && accel="-enable-kvm -cpu host"
# shellcheck disable=SC2086
timeout 120 qemu-system-x86_64 $accel -m 512M -smp 2 \
    -kernel "$kernel" -initrd "$initrd" -append "$append" \
    -nographic -no-reboot -nic none \
    < /dev/null > "$log" 2>&1 || echo "(qemu exit status $?)"
# drop carriage returns and the terminal escape sequences of the firmware
tr -d '\r' < "$log" | sed 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\x1bc//g' > "$log.tmp"
mv "$log.tmp" "$log"
