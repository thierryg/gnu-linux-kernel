#!/bin/sh
# kdump.sh - kexec and kdump inside the VM (booted with crashkernel=256M):
#  1. kexec -l / -u: load and unload a kernel to boot without firmware;
#  2. kexec -p: load a capture kernel into the reserved area, crash the
#     system with SysRq-c, and let the capture kernel read /proc/vmcore.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
D=$(cd "$(dirname "$0")/.." && pwd)
K=/opt/linux/arch/x86/boot/bzImage
run() { echo "\$ $*"; "$@"; }
w() { echo "\$ $*"; sh -c "$*"; }
run grep -o 'crashkernel=[^ ]*' /proc/cmdline
w "grep -i 'crash kernel' /proc/iomem"
run cat /sys/kernel/kexec_crash_size
echo "== kexec -l: stage a kernel for a fast reboot (kexec -e would jump to it)"
run kexec -l $K --reuse-cmdline
run cat /sys/kernel/kexec_loaded
run kexec -u
run cat /sys/kernel/kexec_loaded
echo "== kexec -p: the capture kernel, with a command line that runs kdump-capture.sh"
exe=$(printf 'sh %s/debug/kdump-capture.sh' "$D" | base64 -w0)
cmd=$(sed -e 's/crashkernel=[^ ]*//' -e "s/virtme.exec=\`[^\`]*\`/virtme.exec=\`$exe\`/" \
	/proc/cmdline)
run kexec -p $K --append="$cmd irqpoll nr_cpus=1 reset_devices"
run cat /sys/kernel/kexec_crash_loaded
echo "== crash: echo c > /proc/sysrq-trigger (the capture kernel takes over)"
sync
echo c > /proc/sysrq-trigger
