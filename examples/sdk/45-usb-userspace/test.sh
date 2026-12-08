#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# 45-usb-userspace/test.sh - runs in the lab VM from /work/examples/sdk.
# Bench: configfs mass_storage gadget (1209:0007) backed by a 16 MiB image
# file, on dummy_hcd. Host side: usb-storage + sd -> /dev/sdX, then a
# user-space BOT driver (usbdevfs) that detaches usb-storage, sends SCSI
# commands itself, and gives the interface back.
set -eu
. ./test-lib.sh
. ./40-usb-bulk/bench/usb-lib.sh
D=./45-usb-userspace
L=$CFS/disk/functions/mass_storage.0/lun.0
sdk_begin sdkuusb 'usb-storage|scsi|sd [0-9]|sd[a-z]|Mass Storage|usb 1-1'

sec "backing file: MBR with one partition, a label in the boot code area"
run dd if=/dev/zero of=/tmp/disk.img bs=1M count=16 status=none
run "echo 'start=2048, type=83' | sfdisk -q /tmp/disk.img"
run "printf 'SDK-USB-DISK-v1.' | dd of=/tmp/disk.img conv=notrunc status=none"
run "sfdisk -l /tmp/disk.img | grep -E 'Disk /tmp|disk.img1'"

sec "gadget: mass_storage function"
run usb_bench_start
run modprobe usb-storage
run gadget_create disk 0x1209 0x0007 \"SDK mass storage\"
run gadget_function disk mass_storage.0
run echo /tmp/disk.img \> $L/file
run echo 1 \> $L/removable
run "echo 'SDK     USB disk        0001' > $L/inquiry_string"
run gadget_link disk mass_storage.0
run gadget_bind disk
check "device enumerated" usb_wait 1209 0007
n=50
while [ -z "$(ls /sys/bus/usb/devices/*/host*/target*/*/block 2>/dev/null)" ] &&
    [ $n -gt 0 ]; do
	sleep 0.1; n=$((n-1))
done
B=$(ls /sys/bus/usb/devices/*/host*/target*/*/block 2>/dev/null | head -1)
run echo "block device: $B"
check "SCSI disk attached" [ -n "$B" ]
run sh ./40-usb-bulk/bench/usb-tree.sh

sec "host: the kernel path (usb-storage -> SCSI -> sd -> block)"
run cat /sys/block/$B/device/vendor /sys/block/$B/device/model /sys/block/$B/size
run "cat /proc/partitions | grep -E 'major|$B'"
run "dd if=/dev/urandom of=/tmp/pattern bs=4k count=64 status=none"
run "dd if=/tmp/pattern of=/dev/${B}1 bs=4k oflag=direct status=none"
run "dd if=/dev/${B}1 of=/tmp/back bs=4k count=64 iflag=direct status=none"
check "data written through USB reads back" cmp /tmp/pattern /tmp/back
run "sync; dd if=/tmp/disk.img bs=512 skip=2048 count=512 status=none \
| cmp - /tmp/pattern && echo backing file holds the data"

sec "user space: enumerate with usbdevfs"
run $D/user/sdkuusb_list

sec "user space: a Bulk-Only Transport driver (detach usb-storage, SCSI by hand)"
usbmon_start "$(cat /sys/bus/usb/devices/$(usb_find 1209 0007)/busnum)"
run $D/user/sdkuusb_bot 1209:0007
usbmon_stop 0 > /dev/null
run "grep -E '55534243|55534253' /tmp/usbmon.txt | head -6 | cut -d' ' -f3-"
sleep 1
B2=$(ls /sys/bus/usb/devices/*/host*/target*/*/block 2>/dev/null | head -1)
run echo "block device after reattach: $B2"
check "usb-storage rebound" [ -n "$B2" ]

sec "the same with libusb-1.0 (auto-detach of the kernel driver)"
if [ -x $D/user/sdkuusb_libusb ]; then
	run $D/user/sdkuusb_libusb 1209:0007
	sleep 1
	check "usb-storage rebound after libusb" \
		[ -n "$(ls /sys/bus/usb/devices/*/host*/target*/*/block 2>/dev/null)" ]
else
	echo "libusb-1.0-0-dev not installed: skipped"
fi

sec "teardown"
run gadget_remove disk
# The SCSI host drops its module reference asynchronously after the USB
# disconnect (the sd and sg devices go first): retry rmmod for up to 5 s.
rmmod_retry() {
	ri=0
	while ! rmmod "$1" 2>/dev/null; do
		ri=$((ri + 1))
		[ "$ri" -lt 50 ] || { rmmod "$1"; return 1; }
		sleep 0.1
	done
}
run rmmod_retry usb-storage
sdk_end
