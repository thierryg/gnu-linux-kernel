#!/bin/sh
# run.sh - Part IV (kernel architecture) lab: build everything in the
# container, then run the tests inside the 7.3.8 VM (lab/vm.sh).
#   cd R && tar c lab examples/40-arch | docker run --rm -i --device /dev/kvm \
#     -e VM_CPUS=2 -e VM_MEM=1G lab/kernel:7.3 \
#     sh -c 'tar x && sh examples/40-arch/run.sh' > results/40-arch.txt 2>&1
# SPDX-License-Identifier: BSD-3-Clause
set -eu
EX=$(cd "$(dirname "$0")" && pwd)
LAB=$(cd "$EX/../../lab" && pwd)
KDIR=${KDIR:-/opt/linux}
export KDIR

x() { printf '$ %s\n' "$*"; eval "$*"; }

echo "######## container: builds ########"
x 'gcc --version | head -1'
x "make -s -C $KDIR kernelversion"
for m in waitq memalloc iomap mmapdrv hellofs sckprobe; do
    printf '$ make -C %s W=1 modules  # %s\n' "$KDIR" "$m"
    (cd "$EX/$m" && make 2>&1) | grep -E 'warning|error|LD \[M\]' || true
done
echo '$ make  # nohook: the 2.6-era sys_call_table recipe, expected to FAIL'
(cd "$EX/nohook" && make 2>&1) | grep -E 'ERROR|undefined' || true
mkdir -p "$EX/bin"
for p in wq_test mmap_test newmount syscall_cost sched_demo kmode; do
    x "gcc -O2 -Wall -Wextra -o $EX/bin/$p $EX/user/$p.c"
done
echo '$ make -C /opt/linux/tools/sched_ext scx_simple   # BPF scheduler sample'
make -s -C "$KDIR/tools/sched_ext" scx_simple >/tmp/scx-build.log 2>&1 \
    && ls -l "$KDIR/tools/sched_ext/build/bin/scx_simple" | awk '{print $5, $9}' \
    || tail -5 /tmp/scx-build.log

echo
echo "######## container: source tree ########"
x "sh $EX/scripts/src-stats.sh $KDIR"
x "sh $EX/scripts/subsys-size.sh $KDIR"
echo
x "sh $EX/scripts/page-sizes.sh $KDIR | sed -n '1,24p'"

echo
echo "######## VM 1: 7.3.8, 2 CPUs, 1 GiB ########"
VM_CPUS=2 VM_MEM=1G sh "$LAB/vm.sh" sh "$EX/inner.sh" "$EX"

echo
echo "######## VM 2: same kernel with 6 GiB of RAM: the zones ########"
VM_CPUS=2 VM_MEM=6G sh "$LAB/vm.sh" sh "$EX/scripts/meminfo-decode.sh" zones

echo
echo "######## VM 3 and 4: preempt= on the kernel command line ########"
kvm="--disable-kvm"
[ -w /dev/kvm ] && kvm=""
for mode in full none; do
    echo "\$ vng --run $KDIR --append preempt=$mode ..."
    # shellcheck disable=SC2086
    vng --run "$KDIR" $kvm --cpus 2 --memory 1G --user root \
        --append "preempt=$mode" --exec \
        "grep -o 'preempt=[a-z]*' /proc/cmdline; \
         dmesg | grep -E 'Dynamic Preempt' | sed 's/^\[[ 0-9.]*\] //'; \
         cat /sys/kernel/debug/sched/preempt"
done
