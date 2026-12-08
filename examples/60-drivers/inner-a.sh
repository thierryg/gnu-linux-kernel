#!/bin/sh
# inner-a.sh - runs inside the lab VM: character drivers, block drivers,
# TTY, /dev and udev. Called by run.sh through lab/vm.sh.
# SPDX-License-Identifier: BSD-3-Clause
set -u
E=/work/examples/60-drivers
cd "$E"
x() { echo "\$ $*"; sh -c "$*" 2>&1; rc=$?; [ $rc -eq 0 ] || echo "[exit status $rc]"; }
sec() { printf '\n======== %s ========\n' "$*"; }
dmesg -C

sec "A1. fmsg: the slide 200-204 message queue, 7.3 port"
x insmod fmsg/fmsg.ko
x "grep -E '^Char|fmsg' /proc/devices"
x ls -l /dev/fmsg0
x cat /sys/class/fmsg/fmsg0/uevent
x "printf one > /dev/fmsg0; printf two > /dev/fmsg0; cat /dev/fmsg0 | od -An -c"
x "cat /dev/fmsg0 | wc -c"
x "head -c 100 /dev/zero > /dev/fmsg0"
x "printf hello > /dev/fmsg0; dd if=/dev/fmsg0 bs=2 count=1 status=none"
x rmmod fmsg
echo "--- the slide-267 way: no device_create() assumed, mknod by hand"
x sh scripts/load_manual.sh fmsg/fmsg.ko fmsg /tmp/fmsg-manual
x "echo via-manual-node > /tmp/fmsg-manual; od -An -c /dev/fmsg0"
x rmmod fmsg
x insmod fmsg/fmsg.ko major=240
x "grep fmsg /proc/devices; ls -l /dev/fmsg0"
x rmmod fmsg
x "dmesg | grep fmsg"

sec "A2. ring: blocking ring buffer, poll, fasync, ioctl"
x insmod ring/ring.ko
x "ls -l /dev/ring*; ls /sys/class/ring/"
x sh scripts/devnode-inspect.sh /dev/null /dev/urandom /dev/ring0 /dev/ring1 /dev/kmsg /dev/ptmx /dev/console /dev/ttyS0
x user/ring_test /dev/ring0
x user/ring_ioctl /dev/ring0 decode
x "user/ring_ioctl /dev/ring1 size; user/ring_ioctl /dev/ring1 setsize 64; user/ring_ioctl /dev/ring1 size"
x "printf 'some bytes' > /dev/ring1; user/ring_ioctl /dev/ring1 count; user/ring_ioctl /dev/ring1 setsize 128"
x "user/ring_ioctl /dev/ring1 reset; user/ring_ioctl /dev/ring1 stats"
echo "--- a blocked reader seen from the shell"
x "cat /dev/ring1 & sleep 0.3; cat /proc/\$!/wchan; echo; echo 'woken up by echo' > /dev/ring1; sleep 0.2; kill \$!"
x "dd if=/dev/zero of=/dev/ring1 bs=1 count=200 oflag=nonblock status=none"
x rmmod ring

sec "A3. miscmem: misc device, llseek"
x insmod miscmem/miscmem.ko
x "ls -l /dev/miscmem; grep miscmem /proc/misc"
x user/miscmem_test
x "printf ABCDEF | dd of=/dev/miscmem bs=1 seek=4090 status=none; dd if=/dev/miscmem bs=1 skip=4090 status=none | od -An -c"
x rmmod miscmem

sec "A4. majors"
x "sed -n '1,12p' /proc/devices"
x sh scripts/majors.sh

sec "A5. kramdisk: blk-mq RAM disk"
x insmod kramdisk/kramdisk.ko size_mb=16 hw_queues=2
x "grep -E '^Block|kramdisk' /proc/devices; ls -l /dev/kramdisk0"
x lsblk /dev/kramdisk0
x sh scripts/blkinfo.sh kramdisk0
x user/blk_ioctl /dev/kramdisk0
echo "--- raw I/O with O_DIRECT: write 4 MiB, read back, compare"
x "dd if=/dev/urandom of=/tmp/pat bs=1M count=4 status=none"
x "dd if=/tmp/pat of=/dev/kramdisk0 bs=1M oflag=direct 2>&1 | tail -1"
x "dd if=/dev/kramdisk0 of=/tmp/back bs=1M count=4 iflag=direct 2>&1 | tail -1"
x "cmp /tmp/pat /tmp/back && echo identical"
echo "--- partitions"
x "printf 'label: dos\n,8M,L\n,,L\n' | sfdisk -q /dev/kramdisk0"
x "ls -l /dev/kramdisk0*; cat /proc/partitions | grep -E 'major|kramdisk'"
x lsblk -o NAME,MAJ:MIN,SIZE,TYPE,PHY-SEC,LOG-SEC,ROTA,SCHED /dev/kramdisk0
echo "--- ext4 created by user-space tools, checked and filled with debugfs"
x mkfs.ext4 -q -L drv60 /dev/kramdisk0p1
x "dumpe2fs -h /dev/kramdisk0p1 2>/dev/null | grep -E 'volume name|Block count|Block size|Filesystem features'"
x "debugfs -w -R 'write /etc/os-release os-release' /dev/kramdisk0p1"
x "debugfs -R 'ls -l /' /dev/kramdisk0p1 2>/dev/null"
x "e2fsck -fn /dev/kramdisk0p1"
x "mkdir -p /tmp/mnt; mount -t ext4 /dev/kramdisk0p1 /tmp/mnt"
x "grep -v nodev /proc/filesystems"
echo "--- a real mount: an ISO 9660 image written to partition 2"
x "echo 'hello from an ISO 9660 file system on kramdisk0p2' > /tmp/h.txt"
x python3 -I scripts/mkiso.py /tmp/t.iso hello.txt /tmp/h.txt
x "dd if=/tmp/t.iso of=/dev/kramdisk0p2 bs=2048 status=none"
x "mount -t iso9660 -o ro /dev/kramdisk0p2 /tmp/mnt && ls -l /tmp/mnt && cat /tmp/mnt/hello.txt"
x "grep kramdisk /proc/mounts"
x umount /tmp/mnt
echo "--- I/O scheduler and counters"
x "cat /sys/block/kramdisk0/queue/scheduler; echo mq-deadline > /sys/block/kramdisk0/queue/scheduler; cat /sys/block/kramdisk0/queue/scheduler"
x "ls /sys/kernel/debug/block/kramdisk0/"
x "ls /sys/kernel/debug/block/kramdisk0/hctx0/; cat /sys/kernel/debug/block/kramdisk0/hctx0/tags | head -4"
x "cat /sys/block/kramdisk0/stat"
x "dd if=/dev/kramdisk0 of=/dev/null bs=1M iflag=direct 2>&1 | tail -1"
x rmmod kramdisk
echo "--- the in-tree references: null_blk (blk-mq, no data) and brd"
x "modprobe null_blk nr_devices=1 gb=4 queue_mode=2 submit_queues=2 hw_queue_depth=64"
x sh scripts/blkinfo.sh nullb0
x "dd if=/dev/nullb0 of=/dev/null bs=1M count=4096 iflag=direct 2>&1 | tail -1"
x "mkdir /sys/kernel/config/nullb/demo; echo 64 > /sys/kernel/config/nullb/demo/size; echo 4096 > /sys/kernel/config/nullb/demo/blocksize; echo 1 > /sys/kernel/config/nullb/demo/memory_backed; echo 1 > /sys/kernel/config/nullb/demo/power; ls /sys/kernel/config/nullb/; lsblk -o NAME,MAJ:MIN,SIZE,LOG-SEC /dev/nullb0 /dev/demo"
x "echo 0 > /sys/kernel/config/nullb/demo/power; rmdir /sys/kernel/config/nullb/demo; rmmod null_blk"
x modprobe brd

sec "A6. ttyloop: null-modem TTY pair"
x insmod ttyloop/ttyloop.ko
x "grep -E 'ttyloop|serial|pty' /proc/tty/drivers"
x cat /proc/tty/ldiscs
x "ls -l /dev/ttyloop*; ls /sys/class/tty/ttyloop0/"
x "stty -F /dev/ttyloop1 -a"
x user/tty_test
x "stty -F /dev/ttyloop0 9600 && stty -F /dev/ttyloop0 speed"
x "cat /dev/ttyloop1 & sleep 0.2; echo 'through the cable' > /dev/ttyloop0; sleep 0.2; kill \$!"
x cat /proc/tty/driver/ttyloop
x rmmod ttyloop
x "ls /sys/class/tty/ttyS0/ | paste -sd' '; cat /sys/class/tty/ttyS0/type /sys/class/tty/ttyS0/uartclk"

sec "A7. /dev, devtmpfs, uevents and udev"
x "mount | grep -E 'devtmpfs|/run '"
x "ls /sys/kernel/uevent_helper /proc/sys/kernel/hotplug"
x "pgrep -a systemd-udevd | head -1; udevadm --version"
echo "--- kernel uevents on the netlink socket"
x "user/uevent_listen -t 3 & sleep 0.5; insmod fmsg/fmsg.ko; echo change > /sys/class/fmsg/fmsg0/uevent; rmmod fmsg; wait"
x "timeout 2 udevadm monitor --kernel --udev --subsystem-match=misc & sleep 0.5; insmod miscmem/miscmem.ko; sleep 0.5; rmmod miscmem; wait"
echo "--- a rules file, tested then applied"
x "mkdir -p /run/udev/rules.d; cp udev/99-drv60.rules /run/udev/rules.d/; udevadm control --reload"
x insmod ring/ring.ko
x udevadm settle
x "ls -l /dev/ring0 /dev/drv60/"
x udevadm info /dev/ring0
x "udevadm info --attribute-walk /sys/class/ring/ring0 | sed -n '1,20p'"
x "udevadm test --action=add /sys/class/ring/ring0 2>&1 | sed -n '/99-drv60.rules:/,\$p'"
x "insmod kramdisk/kramdisk.ko; printf 'label: dos\n,,L\n' | sfdisk -q /dev/kramdisk0; udevadm settle; ls -l /dev/disk/by-drv60/"
x "insmod ttyloop/ttyloop.ko; udevadm settle; ls -l /dev/null-modem-*"
x "rmmod ring kramdisk ttyloop; udevadm settle; ls /dev/drv60 /dev/disk/by-drv60 /dev/null-modem-* 2>&1"

sec "A8. kernel log check"
x "dmesg | grep -ciE 'warning|bug:|lockdep|circular|refcount|leak|kasan' ; true"
x "dmesg | grep -iE 'warning|bug:|lockdep|circular|refcount_t|leak|kasan' || echo 'no warnings in dmesg'"
