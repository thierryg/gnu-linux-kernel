#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# hw-inventory.sh [LSMOD_OUT] - what hardware does this machine have and
# which driver handles each device: the facts needed to configure a kernel.
# Optionally saves the lsmod output for "make localmodconfig".
set -eu
echo "$ lspci -nnk"
lspci -nnk 2>/dev/null | sed -n '1,40p'
echo "$ lsusb"
lsusb 2>&1 | head -n 5 || true
echo "$ grep -m1 'model name' /proc/cpuinfo; nproc"
grep -m1 'model name' /proc/cpuinfo; nproc
echo "$ grep -m1 flags /proc/cpuinfo | wc -w"
grep -m1 '^flags' /proc/cpuinfo | wc -w
echo "$ for d in /sys/bus/pci/devices/*; do driver of each device; done"
for dev in /sys/bus/pci/devices/*; do
	drv=$(basename "$(readlink "$dev/driver" 2>/dev/null)" 2>/dev/null || true)
	printf '%s %s:%s class %s -> %s\n' "$(basename "$dev")" \
		"$(cut -c3- "$dev/vendor")" "$(cut -c3- "$dev/device")" \
		"$(cut -c3-6 "$dev/class")" "${drv:-(no driver)}"
done
echo "$ cat /sys/class/dmi/id/{sys_vendor,product_name,bios_version}"
cat /sys/class/dmi/id/sys_vendor /sys/class/dmi/id/product_name \
	/sys/class/dmi/id/bios_version 2>/dev/null || echo "(no DMI)"
echo "$ lsmod"
lsmod
if [ $# -ge 1 ]; then lsmod > "$1"; fi
