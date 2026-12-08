#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# vm-inner.sh - run by run.sh inside the lab VM (kernel 7.3.8): versions seen
# from a running kernel, then the license / taint demonstration.
set -u
d=$(cd "$(dirname "$0")" && pwd)
say() { printf '# %s\n' "$*"; }
x() { say "$*"; "$@" 2>&1; rc=$?; [ "$rc" -ne 0 ] && echo "(exit status $rc)"; return 0; }

x cat /proc/version
x uname -r
x "$d/kver-debian"
x "$d/kver-7.3.8"
echo
dmesg -C
x sh "$d/taint.sh"
x insmod "$d/dual_ok/dual_ok.ko"
x sh "$d/taint.sh"
x insmod "$d/prop_ok/prop_ok.ko"
x sh "$d/taint.sh"
x insmod "$d/prop_gplsym/prop_gplsym.ko"
x insmod "$d/prop_lib/prop_lib.ko"
x insmod "$d/gpl_user/gpl_user.ko"
x insmod "$d/gpl_inherit/gpl_inherit.ko"
say "grep -H . /sys/module/<each demo module>/taint"
for m in dual_ok prop_ok prop_lib gpl_inherit; do grep -H . /sys/module/$m/taint; done
say "lsmod | grep -E 'dual_ok|prop_|gpl_'"
lsmod | grep -E 'dual_ok|prop_|gpl_'
x rmmod prop_lib
x rmmod gpl_inherit prop_lib prop_ok dual_ok
say "the taint mask is sticky: unloading the modules does not clear it"
x sh "$d/taint.sh"
say dmesg
dmesg
