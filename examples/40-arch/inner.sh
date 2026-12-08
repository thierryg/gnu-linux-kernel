#!/bin/sh
# inner.sh - Part IV tests, run as root inside the lab VM by run.sh.
# usage: inner.sh EXAMPLES_DIR
# SPDX-License-Identifier: BSD-3-Clause
set -eu
EX=$1
B=$EX/bin
S=$EX/scripts
cd /tmp
x() { printf '$ %s\n' "$*"; eval "$*"; }
# kernel log of the section, timestamps removed; everything kept for the end
klog() {
    dmesg -c > /tmp/k.log
    cat /tmp/k.log >> /tmp/all.log
    sed 's/^\[[ 0-9.]*\] //' /tmp/k.log | grep -E "$1" || true
}
dmesg -c > /dev/null	# boot messages are not ours
: > /tmp/all.log

echo "======== IV.2 user mode and kernel mode ========"
x "sh $S/kmode-info.sh"
x "$B/kmode"
x "$B/syscall_cost"

echo
echo "======== IV.6 scheduler ========"
x "sh $S/sched-info.sh"
x "$B/sched_demo"
x "sh $S/scx-demo.sh /opt/linux/tools/sched_ext/build/bin/scx_simple"
klog 'sched_ext' >/dev/null
x "sh $S/cyclictest.sh 5000"

echo
echo "======== IV.7 wait queues ========"
x "insmod $EX/waitq/waitq.ko"
x "ls -l /dev/waitq /dev/waitq_manual"
x "$B/wq_test"
x "rmmod waitq"
klog 'waitq'

echo
echo "======== IV.8 memory ========"
x "sh $S/page-sizes.sh | sed -n '/running system/,\$p'"
x "sh $S/meminfo-decode.sh"
x "insmod $EX/memalloc/memalloc.ko"
klog '^(==|  |memalloc)'
x "ls -l /sys/kernel/slab/memalloc_obj"
x "grep -E '^(# name|memalloc_obj|kmalloc-64 )' /proc/slabinfo || true"
x "rmmod memalloc"
klog 'memalloc'
x "grep -E 'HPET|IOAPIC|Kernel (code|data)' /proc/iomem"
x "insmod $EX/iomap/iomap.ko"
klog 'iomap'
x "rmmod iomap"
x "insmod $EX/mmapdrv/mmapdrv.ko"
x "$B/mmap_test"
x "rmmod mmapdrv"
klog 'mmapdrv'
x "cat /proc/self/maps"
x "grep -E '^(Rss|Pss|Shared_Clean|Private_Dirty|Anonymous):' /proc/self/smaps_rollup"

echo
echo "======== IV.5 VFS ========"
x "awk '{printf \"%-6s %-15s\", (NF == 2 ? \$1 : \"\"), \$NF}
     NR % 4 == 0 {print \"\"} END {print \"\"}' /proc/filesystems"
x "insmod $EX/hellofs/hellofs.ko"
x "grep hellofs /proc/filesystems"
x "mkdir -p /tmp/h1 /tmp/h2"
x "mount -t hellofs -o greeting=Bonjour none /tmp/h1"
x "ls -lai /tmp/h1"
x "cat /tmp/h1/hello"
x "cat /tmp/h1/counter; cat /tmp/h1/counter"
x "echo 41 > /tmp/h1/counter; cat /tmp/h1/counter"
x "cat /tmp/h1/vfs"
x "stat -f -c 'type=%T (%t) bsize=%s' /tmp/h1"
x "grep hellofs /proc/self/mountinfo"
x "mount -t hellofs -o colour=blue none /tmp/h2 || echo exit status \$?"
x "$B/newmount /tmp/h2"
x "cat /tmp/h2/hello"
x "findmnt -t hellofs"
x "rmmod hellofs || echo 'rmmod refused: file system still mounted'"
x "umount /tmp/h1 /tmp/h2"
x "rmmod hellofs"
klog 'hellofs'

echo
echo "======== IV.9 system calls ========"
x "sh $S/syscall-trace.sh"
x "insmod $EX/sckprobe/sckprobe.ko comm=cat"
x "cat /proc/sys/kernel/ostype /nonexistent || true"
x "grep do_sys_openat2 /sys/kernel/debug/kprobes/list"
x "rmmod sckprobe"
klog 'sckprobe'

echo
echo "======== kernel log check ========"
dmesg -c >> /tmp/all.log
if grep -E 'WARNING|BUG:|lockdep|Call Trace|KFENCE|UBSAN' /tmp/all.log; then
    echo "kernel log: problems found (above)"
else
    echo "kernel log: no WARNING/BUG/lockdep/KFENCE/UBSAN report"
fi
