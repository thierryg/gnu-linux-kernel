#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# vm-params.sh - run by run.sh inside the lab VM, booted with extra kernel
# command line words: where module parameters come from.
set -u
d=$(cd "$(dirname "$0")" && pwd)
kr=$(uname -r)
say() { printf '# %s\n' "$*"; }
x() { say "$*"; "$@" 2>&1; rc=$?; [ "$rc" -ne 0 ] && echo "(exit status $rc)"; return 0; }
params() { for p in /sys/module/$1/parameters/*; do echo "  $(basename "$p") = $(cat "$p")"; done; }

x cat /proc/cmdline
x sh "$d/cmdline-decode.sh"
say "dmesg | grep -i 'command line'"
dmesg | grep -i 'command line'
say "built-in code: parameters were applied by the kernel during boot"
x cat /sys/module/printk/parameters/time
say "ls /sys/module | wc -l; built-in 'modules' with parameters:"
ls /sys/module | wc -l
ls -d /sys/module/*/parameters | wc -l

say "in-tree loadable module, option on the kernel command line (dummy.numdummies=3)"
x modprobe --dry-run -v dummy
say "grep -rs dummy /etc/modprobe.d /lib/modprobe.d /usr/lib/modprobe.d"
grep -rs dummy /etc/modprobe.d /lib/modprobe.d /usr/lib/modprobe.d
x modprobe dummy
x ip -br link show type dummy
x cat /sys/module/dummy/parameters/numdummies
x rmmod dummy

say "out-of-tree module with insmod: the kernel does NOT read /proc/cmdline for it"
dmesg -C
x insmod "$d/bootparm/bootparm.ko"
params bootparm
x rmmod bootparm
x insmod "$d/bootparm/bootparm.ko" level=3 ports=1,2 mode=fast name=cli foo=1
params bootparm
x sh -c 'echo 9 > /sys/module/bootparm/parameters/level'
say "write 'turbo' to .../mode and 'fast' to .../name (python, to see errno)"
for pv in mode:turbo name:fast; do
    python3 -I -c 'import os, sys
p, v = sys.argv[1].split(":")
try:
    fd = os.open("/sys/module/bootparm/parameters/" + p, os.O_WRONLY)
    os.write(fd, v.encode())
    os.close(fd)
except OSError as e:
    print(p, "<-", v, ":", e.strerror)' "$pv"
done
params bootparm
x rmmod bootparm
x insmod "$d/bootparm/bootparm.ko" mode=turbo
say dmesg
dmesg

say "modprobe: options from modprobe.d AND from /proc/cmdline (kmod adds them)"
m=/tmp/modroot
mkdir -p "$m/lib/modules/$kr/extra"
cp "$d/bootparm/bootparm.ko" "$m/lib/modules/$kr/extra/"
cp "/lib/modules/$kr/modules.builtin" "/lib/modules/$kr/modules.builtin.modinfo" \
    "$m/lib/modules/$kr/"
echo extra/bootparm.ko > "$m/lib/modules/$kr/modules.order"
x depmod -b "$m" "$kr"
dmesg -C
x modprobe -d "$m" -v bootparm
params bootparm
x modprobe -d "$m" -r bootparm
x modprobe -d "$m" -C "$d/modprobe.d" -v bootparm
params bootparm
x modprobe -d "$m" -r bootparm
say "modprobe -d $m -C $d/modprobe.d --showconfig | grep bootparm"
modprobe -d "$m" -C "$d/modprobe.d" --showconfig | grep bootparm
say dmesg
dmesg
