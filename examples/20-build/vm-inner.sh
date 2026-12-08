#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# vm-inner.sh EXDIR OUTDIR - everything that must run on the lab kernel
# (booted by lab/vm.sh): hardware inventory, KASLR, the Kbuild demo and DKMS
# modules, live patching, bug-report facts.
set -u   # keep going: each step reports its own errors
ex=$1 out=$2
k=/opt/linux
echo "##### hardware inventory"
sh "$ex/hw-inventory.sh" "$out/lsmod.txt" || echo "!!! failed"
echo "##### System.map vs /proc/kallsyms"
sh "$ex/kallsyms-vs-sysmap.sh" "$k" || echo "!!! failed"
echo "##### kbuild-demo modules"
cd "$out/kbuild-demo"
echo "# insmod kbd_core.ko && insmod kbd_user.ko && insmod sub/kbd_sub.ko"
insmod kbd_core.ko; insmod kbd_user.ko; insmod sub/kbd_sub.ko
echo "# cat /sys/kernel/debug/kbd_core/answer; cat /sys/module/kbd_core/refcnt"
cat /sys/kernel/debug/kbd_core/answer; cat /sys/module/kbd_core/refcnt
echo "# grep kbd_ /proc/kallsyms | grep -v __"
grep -E ' (kbd_add|kbd_ns_magic|kbd_helper_double)\b' /proc/kallsyms | awk \
	'{print $2, $3, $4}'
echo "# rmmod kbd_core   (still used by kbd_user)"
rmmod kbd_core 2>&1 || true
rmmod kbd_sub kbd_user kbd_core
dmesg | grep -E 'kbd_' | sed 's/^\[ *[0-9.]*\] //'
echo "##### DKMS-installed module"
# virtme-ng maps the guest's /lib/modules/$(uname -r) to the modules of the
# build tree it booted (virtme_link_mods), not to the container's
# /lib/modules where DKMS installed: modprobe cannot see the DKMS module.
echo "# modinfo -n kdemo_dkms"
modinfo -n kdemo_dkms 2>&1
d=/var/lib/dkms/kdemo_dkms/1.0/$(uname -r)/$(uname -m)/module
echo "# insmod $d/kdemo_dkms.ko greeting=bonjour"
insmod "$d/kdemo_dkms.ko" greeting=bonjour
cat /sys/module/kdemo_dkms/parameters/greeting
rmmod kdemo_dkms
dmesg | grep kdemo_dkms | sed 's/^\[ *[0-9.]*\] //'
echo "##### signed module (no CONFIG_MODULE_SIG: the signature is ignored)"
insmod "$out/sign/m.ko" && rmmod kdemo_dkms && echo "signed copy loaded and unloaded"
echo "##### live patching"
sh "$ex/livepatch-demo.sh" "$out/klp_version/klp_version.ko" || echo "!!! failed"
echo "##### bug report facts (with an out-of-tree module loaded)"
insmod "$out/kbuild-demo/kbd_core.ko"
sh "$ex/bug-report-info.sh" "$k" || echo "!!! failed"
rmmod kbd_core
echo "##### dmesg warnings during the whole session"
dmesg | grep -E 'WARNING|BUG|lockdep|Call Trace' || echo none
