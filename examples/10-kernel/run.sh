#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# run.sh - Part I examples: the kernel tree, versions, process and licensing.
# Run in the lab container from the repository root:
#   tar c lab examples/10-kernel | docker run --rm -i --device /dev/kvm \
#     -e VM_CPUS=2 -e VM_MEM=1G lab/kernel:7.3 sh -c 'tar x && sh examples/10-kernel/run.sh'
set -eu
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../.." && pwd)
KDIR=${KDIR:-/opt/linux}
export KDIR
say() { printf '$ %s\n' "$*"; }
run() { say "$*"; "$@"; }
section() { printf '\n======== %s ========\n' "$*"; }
cd "$here"

section "I.1 V7 Unix system calls in 7.3.8"
run sh v7-syscalls.sh "$KDIR"

section "I.4 kernel versions"
run sh kver.sh "$KDIR"
say "uname -r    # in the container: the HOST kernel (containers share it)"
uname -r
say gcc -Wall -Wextra -O2 -o kver-debian kver.c
gcc -Wall -Wextra -O2 -o kver-debian kver.c
say gcc -Wall -Wextra -O2 -I/opt/linux-headers/include -o kver-7.3.8 kver.c
gcc -Wall -Wextra -O2 -I/opt/linux-headers/include -o kver-7.3.8 kver.c
say "dpkg-query -W linux-libc-dev   # the headers of the distribution"
dpkg-query -W linux-libc-dev

section "I.3 kernel.org releases (saved copy of releases.json)"
run python3 -I releases.py releases-2026-12-08.json 7.4-rc6 7.4-rc3 7.3.8 7.3.2 \
    6.18.67 6.12.100 6.1.194 5.15.227 5.10.240 7.2.15 2.6.32

section "I.2 size of the 7.3.8 source tree"
run sh tree-stats.sh "$KDIR"

section "I.2 architectures"
run sh arch-list.sh "$KDIR"

section "I.3 MAINTAINERS"
run sh maintainers-stats.sh "$KDIR"

section "I.3 patch flow"
run sh patchflow.sh "$KDIR"

section "I.5 SPDX license identifiers"
run sh spdx-survey.sh "$KDIR"

section "I.5 exported symbols"
run sh exports-survey.sh "$KDIR"

section "I.5 MODULE_LICENSE() of the modules of 7.3.8"
run sh modlicense-survey.sh 7.3.8

section "I.5 building the license demo modules"
for m in dual_ok prop_ok prop_lib; do
    run make -s -C $m KDIR="$KDIR"
done
for m in gpl_user gpl_inherit; do
    run make -s -C $m KDIR="$KDIR"
done
say make -s -C no_license "   # expected to fail"
make -s -C no_license KDIR="$KDIR" 2>&1 || echo "(exit status $?)"
say make -s -C prop_gplsym "   # expected to fail"
make -s -C prop_gplsym KDIR="$KDIR" 2>&1 || echo "(exit status $?)"
say make -s -C prop_gplsym KBUILD_MODPOST_WARN=1 "   # no: this is not a warning"
make -s -C prop_gplsym KDIR="$KDIR" KBUILD_MODPOST_WARN=1 2>&1 | head -n 1 || true
run make -s -C prop_gplsym KDIR="$KDIR" KCFLAGS=-DDEMO_GPL
run python3 -I set-license.py prop_gplsym/prop_gplsym.ko Proprietary
run modinfo -F license prop_ok/prop_ok.ko
run modinfo prop_gplsym/prop_gplsym.ko

section "I.4/I.5 loading them in the 7.3.8 VM"
say lab/vm.sh sh examples/10-kernel/vm-inner.sh
cd "$top"
lab/vm.sh sh "$here/vm-inner.sh"

cd "$here"
for m in dual_ok prop_ok prop_lib gpl_user gpl_inherit no_license prop_gplsym; do
    make -s -C $m KDIR="$KDIR" clean
done
rm -f kver-debian kver-7.3.8
