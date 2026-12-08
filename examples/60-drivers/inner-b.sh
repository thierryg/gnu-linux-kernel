#!/bin/sh
# inner-b.sh - runs inside the lab VM started with
#   -device edu -device qemu-xhci,id=xhci -device usb-tablet,bus=xhci.0
# PCI (the edu driver), module autoloading through modaliases, USB (xHCI,
# dummy_hcd + configfs Loopback gadget, the lbusb driver).
# SPDX-License-Identifier: BSD-3-Clause
set -u
E=/work/examples/60-drivers
cd "$E"
x() { echo "\$ $*"; sh -c "$*" 2>&1; rc=$?; [ $rc -eq 0 ] || echo "[exit status $rc]"; }
sec() { printf '\n======== %s ========\n' "$*"; }
dmesg -C
# The edu device's address depends on how many devices virtme-ng adds.
dev=$(dirname "$(grep -l 0x11e8 /sys/bus/pci/devices/*/device)")
bdf=$(basename "$dev")
echo "edu device found at $bdf"

sec "B1. PCI enumeration"
x lspci -nn
x lspci -t
x "lspci -vvv -nn -s $bdf"
x "ls $dev | paste -sd' '"
x "cat $dev/vendor $dev/device $dev/class $dev/revision $dev/irq $dev/resource | head -4"
x "sh scripts/pci-cfgdump.sh $bdf"
x "setpci -s $bdf VENDOR_ID DEVICE_ID COMMAND STATUS CAPABILITIES"
x "setpci -s $bdf 0x40.l"
x "setpci -s $bdf COMMAND=0x400:0x400; setpci -s $bdf COMMAND; setpci -s $bdf COMMAND=0:0x400; setpci -s $bdf COMMAND"
x "lspci -x -s $bdf"

sec "B2. MODULE_DEVICE_TABLE, modules.alias and automatic loading"
x "modinfo edu/edu.ko | grep -E '^(alias|vermagic|description|depends|name)'"
x "sh scripts/modalias.sh $dev"
x "mkdir -p /lib/modules/\$(uname -r)/extra; cp edu/edu.ko lbusb/lbusb.ko /lib/modules/\$(uname -r)/extra/; depmod -a"
x "grep -E 'edu|lbusb' /lib/modules/\$(uname -r)/modules.alias"
x "sh scripts/modalias.sh $dev"
x "mkdir -p /run/udev/rules.d; cp udev/99-drv60.rules /run/udev/rules.d/; udevadm control --reload"
echo "--- replay the 'add' uevent: systemd-udevd runs kmod on MODALIAS"
x "udevadm trigger --action=add $dev; udevadm settle; lsmod | grep -E '^edu'"
x "cat /run/drv60-udev.log"
x "readlink $dev/driver; dmesg | grep -E 'edu' | tail -3"

sec "B3. The bound device"
x "lspci -vv -nn -k -s $bdf | grep -E 'Control|Status|Region|MSI|Kernel'"
x "ls $dev/msi_irqs; grep edu /proc/interrupts"
x "sh scripts/pci-cfgdump.sh $bdf | grep -E 'command|BusMaster|MSI'"
x "cat $dev/ident"
x "echo 0x12345678 > $dev/liveness; cat $dev/liveness"
x "for n in 1 5 10 12; do echo \$n > $dev/factorial; echo \"\$n! = \$(cat $dev/factorial)\"; done"
x "echo 1024 > $dev/dma_test; echo 2048 > $dev/dma_test; dmesg | grep 'DMA round' "
x "/bin/echo 4096 > $dev/dma_test"
x "echo 0x1000 > $dev/raise_irq; sleep 0.1; cat $dev/irq_count"
x "grep edu /proc/interrupts"
x "ls /sys/bus/pci/drivers/edu/"
echo "--- manual unbind / bind through sysfs"
x "echo $bdf > /sys/bus/pci/drivers/edu/unbind; readlink $dev/driver || echo unbound"
x "echo $bdf > /sys/bus/pci/drivers/edu/bind; readlink $dev/driver"
x rmmod edu
x "dmesg | grep edu"

sec "B4. USB: xHCI, hubs, an emulated device without a driver"
x lsusb
x lsusb -t
x sh scripts/usbtree.sh
x "lsusb -v -d 0627:0001 2>/dev/null | grep -E 'bcdUSB|idVendor|idProduct|bNumConfigurations|bInterfaceClass|bEndpointAddress|bmAttributes|Transfer Type|wMaxPacketSize|bInterval' | head -12"
x "head -12 /sys/kernel/debug/usb/devices"
x modprobe usbmon

sec "B5. USB: a gadget on dummy_hcd and the lbusb driver"
x sh scripts/usb-gadget-loopback.sh up
x "i=0; while [ ! -e /dev/lbusb0 ] && [ \$i -lt 50 ]; do sleep 0.1; i=\$((i+1)); done; udevadm settle; ls /dev/lbusb0"
x "lsusb | grep 1d6b:0104"
x "lsusb -v -d 1d6b:0104 2>/dev/null | sed -n '/^Device Descriptor/,\$p' | grep -vE '^ *$' | head -60"
x sh scripts/usbtree.sh
x "lsmod | grep -E '^(lbusb|dummy_hcd|usb_f_ss_lb|libcomposite)'"
x "ls -l /dev/lbusb0 /dev/usb-loopback-*"
x udevadm info /dev/lbusb0
x user/lbusb_test
x "dmesg | grep -E 'lbusb|dummy|usb [0-9]' | tail -12"
x sh scripts/usb-gadget-loopback.sh down
x "udevadm settle; ls /dev/lbusb* 2>&1; dmesg | grep lbusb | tail -1"
x "rmmod lbusb usb_f_ss_lb libcomposite dummy_hcd"

sec "B6. kernel log check"
x "dmesg | grep -iE 'warning|bug:|lockdep|circular|refcount_t|leak|kasan' || echo 'no warnings in dmesg'"
