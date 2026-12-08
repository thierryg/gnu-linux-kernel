#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 21-uio: runs inside the lab VM (with -device edu).
set -eu
. ./test-lib.sh
D=./21-uio
sdk_begin sdkuio 'sdkuio|uio'

sec "A. a UIO kernel stub of our own (faux device, two maps, custom IRQ)"
run modinfo -F depends $D/sdkuio.ko
run modprobe uio
run insmod $D/sdkuio.ko period_ms=20
wait_for /sys/devices/faux/sdkuio
U=$(basename "$(ls -d /sys/devices/faux/sdkuio/uio/uio* | head -1)" || true)
run "ls /sys/devices/faux/sdkuio/uio/"
run "cat /sys/class/uio/$U/name /sys/class/uio/$U/version"
run "grep . /sys/class/uio/$U/maps/map*/name /sys/class/uio/$U/maps/map*/size"
run $D/user/uio_sdk_test
run rmmod sdkuio

sec "B. uio_pci_generic on the edu device (new_id, then a user-space driver)"
BDF=$(basename "$(dirname "$(grep -l 0x11e8 /sys/bus/pci/devices/*/device)")")
echo "edu device at $BDF"
run modprobe uio_pci_generic
run "echo '1234 11e8' > /sys/bus/pci/drivers/uio_pci_generic/new_id"
wait_for /sys/bus/pci/devices/$BDF/uio
U=$(ls /sys/bus/pci/devices/$BDF/uio)
run "readlink /sys/bus/pci/devices/$BDF/driver; ls /sys/bus/pci/devices/$BDF/uio"
run "lspci -v -s $BDF | grep -E 'Kernel driver|IRQ'"
run $D/user/uio_edu $BDF /dev/$U
run "grep uio_pci_generic /proc/interrupts | sed 's/  */ /g'"
run "setpci -s $BDF COMMAND"
run "echo $BDF > /sys/bus/pci/drivers/uio_pci_generic/unbind"
run "echo '1234 11e8' > /sys/bus/pci/drivers/uio_pci_generic/remove_id"
run rmmod uio_pci_generic
sdk_end
