#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# inner-main.sh - runs inside the lab VM (see run.sh). Every command is
# echoed as "$ command" before its output.
set -u
cd "$(dirname "$0")" || exit 1
x() { printf '$ %s\n' "$*"; sh -c "$*" 2>&1; }
klog() { dmesg | sed -n "s/^\[[ 0-9.]*\] //p" | grep -E "$1"; }
dmesg -n 1
dmesg > /tmp/boot.log      # the log is cleared before each experiment

echo "### VII.1 kernel threads"
x uname -r
x nproc
x insmod kthreads/kthread_demo.ko
x scripts/kthreads.sh
x scripts/kthreads.sh kdemo
x 'echo 1 > /sys/module/kthread_demo/parameters/park'
x 'ps -o pid,stat,wchan:20,comm -p $(pgrep kdemo-main)'
x 'echo 0 > /sys/module/kthread_demo/parameters/park'
x 'ps -o pid,stat,wchan:20,comm -p $(pgrep kdemo-main)'
x cat /sys/power/state
x 'echo freezer > /sys/power/pm_test'
x 'echo freeze > /sys/power/state'
x 'echo none > /sys/power/pm_test'
x rmmod kthread_demo
x "dmesg | grep -E 'kdemo|PM: |Freezing|Restarting|freezing' | sed 's/^\[[ 0-9.]*\] //'"

echo "### VII.2 synchronization"
x insmod sync/sync_demo.ko
x rmmod sync_demo
klog 'sync: '
x zcat /proc/config.gz '|' grep -E \
  "'^CONFIG_(PREEMPT|PREEMPT_LAZY|PREEMPT_DYNAMIC|PREEMPT_RT|PROVE_LOCKING)[= ]'"
x cat /sys/kernel/debug/sched/preempt
x scripts/lockbench.sh lockbench/lockbench.ko 200000 1 2 4
x "grep -E 'lock-classes|direct dependencies|max locking depth' /proc/lockdep_stats"

echo "### VII.3 time"
x zcat /proc/config.gz '|' grep -E \
  "'^CONFIG_(HZ|HZ_[0-9]+|NO_HZ_IDLE|NO_HZ_FULL|HIGH_RES_TIMERS)='"
x cat /sys/devices/system/clocksource/clocksource0/current_clocksource \
      /sys/devices/system/clocksource/clocksource0/available_clocksource
x "grep -m1 -A1 'cpu: 0' /proc/timer_list; grep -m1 'resolution' /proc/timer_list"
dmesg -C
x insmod timers/timer_demo.ko
x rmmod timer_demo
klog 'timers: '
x user/sleepjitter 1000 1000
x user/sleepjitter 100 2000
x cyclictest -q -m -D 3 -i 200 -p 80 -t 2

echo "### VII.4 deferred work"
x cat /proc/softirqs
dmesg -C
x insmod deferred/deferred_demo.ko
x scripts/wq-list.sh
x rmmod deferred_demo
klog 'deferred: '
x scripts/softirq-watch.sh -- ping -q -f -c 3000 127.0.0.1

echo "### VII.5 lists"
dmesg -C
x insmod lists/lists_demo.ko
x rmmod lists_demo
klog 'lists: '

echo "### VII.6 interrupts"
x head -12 /proc/interrupts
x "grep -E '^ *(NMI|LOC|IWI|RES|CAL|TLB):' /proc/interrupts"
x "grep ^intr /proc/stat | cut -c1-70"
BDF=$(lspci -D -n -d 1234:11e8 | awk '{ print $1 }')
D=/sys/bus/pci/devices/$BDF
x lspci -nn -s "$BDF"
dmesg -C
x insmod edu_svc/edu_svc.ko
klog 'edu_svc'
IRQ=$(awk '/edu_svc/ { sub(":", "", $1); print $1 }' /proc/interrupts)
x "grep -E 'CPU|edu_svc' /proc/interrupts"
x ls "$D/msi_irqs"
x scripts/kthreads.sh irq/
x scripts/irq-affinity.sh "$IRQ"
x scripts/irqrate.sh -- sh -c "'echo 2000 > $D/raise'"
x scripts/irq-affinity.sh "$IRQ" 0
x scripts/irqrate.sh -- sh -c "'echo 2000 > $D/raise'"
x scripts/irq-affinity.sh "$IRQ" 1
x scripts/irqrate.sh -- sh -c "'echo 2000 > $D/raise'"
x cat "$D/stats"
x scripts/irq-affinity.sh -a
x scripts/dma-info.sh "$BDF"
x rmmod edu_svc
klog 'edu_svc.*remove'
x scripts/gpiosim.sh create svc svc-bank 4
dmesg -C
x insmod gpiosim_irq/gpiosim_irq.ko
for _ in 1 2 3; do
    x scripts/gpiosim.sh pull svc 0 up; sleep 0.1
    x scripts/gpiosim.sh pull svc 0 down; sleep 0.1
done
x "grep -E 'CPU|gpiosim' /proc/interrupts"
x cat /sys/module/gpiosim_irq/parameters/hard_count
x scripts/kthreads.sh gpiosim
x rmmod gpiosim_irq
x scripts/gpiosim.sh destroy svc
klog 'gpiosim_irq'

echo "### VII.7 I/O ports and I/O memory"
x head -14 /proc/ioports
dmesg -C
x insmod pio_mmio/pio_mmio.ko
x "grep -E 'svc|rtc' /proc/ioports"
x rmmod pio_mmio
klog 'pio: '
x "grep -i -E 'hpet|IOAPIC|0000:00:0b.0|System RAM|Kernel' /proc/iomem"
x user/devport
x zcat /proc/config.gz '|' grep -E \
  "'^# CONFIG_IO_STRICT|^CONFIG_(STRICT_DEVMEM|DEVMEM|DEVPORT|SECURITY_LOCKDOWN_LSM)='"
x 'cat /sys/kernel/security/lockdown 2>/dev/null || echo "lockdown LSM not built in"'

echo "### VII.8 DMA and the old hdparm example"
x 'grep -i -E "ata[0-9].*(DMA|configured)" /tmp/boot.log | sed "s/^\[[ 0-9.]*\] //"'
x hdparm /dev/sda
x hdparm -d1 /dev/sda
x "hdparm -I /dev/sda 2>/dev/null | grep -i -E 'model|dma|pio'"
x 'cat /sys/class/ata_device/dev*/xfer_mode'

echo "### VII.9 procfs, sysfs, debugfs"
x "mount | grep -E '^(proc|sysfs|debugfs|configfs|tracefs|securityfs) '"
x cat /proc/version
x head -3 /proc/meminfo
x "tr '\\0' ' ' < /proc/1/cmdline; echo"
dmesg -C
x insmod pseudofs/pseudofs_demo.ko
x cat /proc/perso
x cat /proc/perso
x 'echo 41 > /proc/perso'
x cat /proc/perso
x '/bin/echo abc > /proc/perso'
x cat /proc/svc_demo/stats /proc/svc_demo/items
x ls -l /sys/kernel/svc_demo
x 'echo 25 > /sys/kernel/svc_demo/threshold'
x 'echo 3 > /sys/kernel/debug/svc_demo/trigger'
x cat /sys/kernel/debug/svc_demo/state
x scripts/pseudofs-walk.sh /proc/svc_demo /sys/kernel/svc_demo /sys/kernel/debug/svc_demo
x DEPTH=1 scripts/pseudofs-walk.sh /sys/module/pseudofs_demo
x rmmod pseudofs_demo
klog 'pseudofs'

echo "### final kernel log check"
x "dmesg | grep -c -E 'WARNING|BUG:|circular locking|KASAN|UBSAN|refcount_t' || true"
