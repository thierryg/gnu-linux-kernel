#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# run.sh - Part VII (kernel services): build every module and program in the
# lab container, then run two VM sessions:
#   inner-main.sh      kthreads, locking, time, deferred work, lists, IRQs,
#                      I/O, DMA, procfs/sysfs/debugfs (QEMU edu + pc-testdev
#                      devices and an IDE disk are attached)
#   inner-pitfalls.sh  deliberate bugs: a lockdep AB-BA splat, a workqueue
#                      flags warning and a DMA mask overflow (fresh kernel,
#                      because lockdep stops after its first report)
set -eu
E=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$E/../.." && pwd)
cd "$E"
echo "== build ($(make -s -C "${KDIR:-/opt/linux}" kernelversion), W=1)"
for m in kthreads sync lockdep_abba lockbench timers deferred lists gpiosim_irq \
         edu_svc pio_mmio pseudofs; do
    echo "\$ make -C $m"
    make -s -C "$m" 2>&1 | grep -v '^  [A-Z]' || true
done
for p in sleepjitter devport; do
    echo "\$ gcc -O2 -Wall -Wextra -o user/$p user/$p.c"
    gcc -O2 -Wall -Wextra -o "user/$p" "user/$p.c"
done
ls -1 */*.ko | sed 's/^/built: /'
rm -f ide.img; truncate -s 64M ide.img     # a blank IDE disk for hdparm

cd "$R"
echo "== VM 1: services"
VM_CPUS=${VM_CPUS:-2} lab/vm.sh \
    -q "-device edu -device pc-testdev -drive file=$E/ide.img,format=raw,if=ide" \
    sh "$E/inner-main.sh"
echo "== VM 2: pitfalls"
VM_CPUS=${VM_CPUS:-2} lab/vm.sh -q "-device edu" sh "$E/inner-pitfalls.sh"
rm -f "$E/ide.img"
