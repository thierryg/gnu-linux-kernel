#!/bin/sh
# vm.sh - run a command inside the lab kernel, booted under QEMU/KVM.
#
#   lab/vm.sh [-q "extra qemu options"] [-a "extra kernel parameters"] COMMAND...
#
# virtme-ng boots $KDIR's bzImage with the container's own root file system
# (shared read-only, with /tmp and /work writable) so the guest sees exactly the
# same tools and the same /work tree as the container. The command's output goes
# to stdout; the guest's exit status is returned.
#   KDIR=/opt/linux-kasan lab/vm.sh ...   boots the KASAN kernel instead
# SPDX-License-Identifier: BSD-3-Clause
set -eu
KDIR=${KDIR:-/opt/linux}
qemu=""
append=""
while [ $# -gt 0 ]; do
    case $1 in
        -q) qemu=$2; shift 2 ;;
        -a) append=$2; shift 2 ;;
        *) break ;;
    esac
done
kvm="--disable-kvm"
[ -w /dev/kvm ] && kvm=""
# shellcheck disable=SC2086
exec vng --run "$KDIR" $kvm --cpus "${VM_CPUS:-4}" --memory "${VM_MEM:-2G}" \
    --rwdir /work --user root ${qemu:+--qemu-opts="$qemu"} \
    ${append:+--append "$append"} --exec "$*"
