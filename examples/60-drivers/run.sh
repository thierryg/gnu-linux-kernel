#!/bin/sh
# run.sh - Part VI examples: builds the seven drivers (W=1) and the user
# programs in the container, then boots the lab kernel three times:
#   A: character, block, TTY, /dev and udev          (inner-a.sh)
#   B: PCI edu driver and USB, with QEMU devices     (inner-b.sh)
#   K: everything again on the KASAN kernel          (inner-k.sh)
# Usage (from the repository root, as in CONVENTIONS):
#   tar c lab examples | docker run --rm -i --device /dev/kvm ... \
#       lab/kernel:7.3 sh -c 'tar x && sh examples/60-drivers/run.sh'
# SPDX-License-Identifier: BSD-3-Clause
set -eu
R=$(cd "$(dirname "$0")/../.." && pwd)
E=$R/examples/60-drivers
MODS="fmsg ring miscmem kramdisk edu lbusb ttyloop"
QEMU_DEVS="-device edu -device qemu-xhci,id=xhci -device usb-tablet,bus=xhci.0"

echo "### build: kernel modules against $(make -s -C /opt/linux kernelversion) (W=1)"
for m in $MODS; do
	echo "\$ make -C $m"
	make -s -C "$E/$m" KDIR=/opt/linux 2>&1
done
echo "\$ make -C user"
make -s -C "$E/user" 2>&1
( cd "$E" && ls -l */*.ko | awk '{print $5, $NF}' )

echo "### build: the same modules for the KASAN kernel"
mkdir -p /tmp/kasan
for m in $MODS; do
	rm -rf "/tmp/kasan/src-$m"; cp -r "$E/$m" "/tmp/kasan/src-$m"
	make -s -C /opt/linux-kasan M="/tmp/kasan/src-$m" W=1 modules 2>&1
	cp "/tmp/kasan/src-$m/$m.ko" /tmp/kasan/
done
modinfo -F vermagic /tmp/kasan/ring.ko

cd "$R"
echo; echo "### VM A: lab/vm.sh sh inner-a.sh"
lab/vm.sh sh "$E/inner-a.sh"
echo; echo "### VM B: lab/vm.sh -q \"$QEMU_DEVS\" sh inner-b.sh"
lab/vm.sh -q "$QEMU_DEVS" sh "$E/inner-b.sh"
echo; echo "### VM K: KDIR=/opt/linux-kasan lab/vm.sh -q \"$QEMU_DEVS\" sh inner-k.sh"
KDIR=/opt/linux-kasan lab/vm.sh -q "$QEMU_DEVS" sh "$E/inner-k.sh"
