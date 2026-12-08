#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 22-vfio: runs inside the lab VM twice (see vms): with a virtual
# IOMMU ($SDK_VM = iommu) and without (noiommu).
set -eu
. ./test-lib.sh
D=./22-vfio
sdk_begin "vfio-$SDK_VM" 'vfio|DMAR|edu'
BDF=$(basename "$(dirname "$(grep -l 0x11e8 /sys/bus/pci/devices/*/device)")")
echo "edu device at $BDF"

sec "IOMMU state"
run "ls /sys/kernel/iommu_groups | wc -l"
try "readlink /sys/bus/pci/devices/$BDF/iommu_group"
run "ls /sys/class/iommu/ && cat /proc/cmdline | grep -o 'intel_iommu=[a-z]*' || echo 'no IOMMU'"

sec "bind the device to vfio-pci (driver_override)"
run modprobe vfio-pci
[ "$SDK_VM" = noiommu ] && run cat /sys/module/vfio/parameters/enable_unsafe_noiommu_mode
run "echo vfio-pci > /sys/bus/pci/devices/$BDF/driver_override"
run "echo $BDF > /sys/bus/pci/drivers_probe"
run "readlink /sys/bus/pci/devices/$BDF/driver"
run "ls -l /dev/vfio/"

sec "the user-space driver"
run $D/user/vfio_edu $BDF

sec "give the device back"
run "echo $BDF > /sys/bus/pci/drivers/vfio-pci/unbind"
run "echo > /sys/bus/pci/devices/$BDF/driver_override"
run "cat /proc/sys/kernel/tainted"
sdk_end
