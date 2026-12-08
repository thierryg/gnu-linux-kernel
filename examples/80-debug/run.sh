#!/bin/sh
# run.sh - Part VIII (debugging, tracing, profiling): build the modules and
# tools in the container, then run every demonstration in lab VMs.
# Run from the repository root inside the lab image:
#   sh examples/80-debug/run.sh
# SPDX-License-Identifier: BSD-3-Clause
set -eu
cd "$(dirname "$0")"
D=$(pwd)
LAB=$(cd ../../lab && pwd)
KDIR=${KDIR:-/opt/linux}
KASAN=/opt/linux-kasan
export VM_CPUS=${VM_CPUS:-2} VM_MEM=${VM_MEM:-1G}

section() { printf '\n######## %s\n\n' "$*"; }
# lab/vm.sh, plus a variant with extra kernel parameters (vng --append)
vm() { "$LAB/vm.sh" "$@" || echo "(VM exit status $?)"; }
vmx() {
	k=$1 a=$2; shift 2
	vng --run "$k" --cpus "$VM_CPUS" --memory "$VM_MEM" --rwdir /work \
		--user root --append "$a" --exec "$*" || echo "(VM exit status $?)"
}
inner() { f=/work/80-$1.sh; shift; printf '%s\n' "$@" > "$f"; echo "$f"; }

section "build: modules (W=1) for $KDIR and the KASAN kernel"
for m in printk_demo dyndbg_demo oops_demo kprobe_demo tev_demo \
	 ftrace_ops_demo memdebug_demo; do
	echo "\$ make -C $m"
	make -s -C "$m" KDIR="$KDIR" 2>&1
done
echo "\$ make -C kasan_demo KDIR=$KASAN"
make -s -C kasan_demo KDIR="$KASAN" 2>&1
ls ./*/*.ko
section "build: gdb scripts, page_owner_sort, getdelays"
[ -e "$KDIR/vmlinux-gdb.py" ] || make -s -C "$KDIR" scripts_gdb
echo "\$ cc -o /work/page_owner_sort tools/mm/page_owner_sort.c"
cc -O2 -o /work/page_owner_sort "$KDIR/tools/mm/page_owner_sort.c" 2>&1 | head -3
echo "\$ cc -o /work/getdelays tools/accounting/getdelays.c"
cc -O2 -I"$KDIR/usr/include" -o /work/getdelays "$KDIR/tools/accounting/getdelays.c" 2>&1 | head -3
command -v drgn > /dev/null || [ -x /opt/venv/bin/drgn ] || \
	/opt/venv/bin/pip install -q drgn 2>&1 | tail -1 || true

section "VM 1: printk, dynamic debug, oopses, kprobes, /proc/kcore, drgn"
vm sh "$(inner basic \
	"sh $D/scripts/printk-levels.sh" \
	"sh $D/scripts/dyndbg.sh" \
	"sh $D/scripts/oops-capture.sh /work/oops-dmesg.txt" \
	"sh $D/scripts/kprobes.sh" \
	"sh $D/debug/kcore-gdb.sh" \
	"sh $D/debug/drgn-live.sh")"
section "container: decode the saved oops"
sh scripts/decode-oops.sh /work/oops-dmesg.txt "$KDIR" "$D"
echo "-- the full first WARN and UBSAN reports, from the saved log"
sed -n '/cut here/,/end trace/p' /work/oops-dmesg.txt | sed -n '1,12p'
echo "\$ grep -A6 'UBSAN:' /work/oops-dmesg.txt | head -8"
grep -A6 'UBSAN:' /work/oops-dmesg.txt | head -8
echo "\$ grep -A3 KFENCE /work/oops-dmesg.txt | head -12"
grep -A3 'KFENCE' /work/oops-dmesg.txt | head -12

section "VM 2: KASAN kernel ($KASAN)"
vmx "$KASAN" "kasan_multi_shot" sh "$D/scripts/kasan.sh"

section "VM 3: ftrace"
vm sh "$(inner ftrace \
	"sh $D/ftrace/tracefs-tour.sh" \
	"sh $D/ftrace/function.sh" \
	"sh $D/ftrace/events.sh" \
	"sh $D/ftrace/recipes.sh" \
	"sh $D/ftrace/frontends.sh" \
	"sh $D/ftrace/latency.sh" \
	"sh $D/ftrace/overhead.sh")"

section "VM 4: boot-time tracing, readprofile, ftrace_dump_on_oops"
vmx "$KDIR" "trace_event=initcall:initcall_finish trace_buf_size=4M ftrace_dump_on_oops ftrace=function ftrace_filter=do_sys_openat2 profile=2" \
	sh "$(inner boot "sh $D/scripts/readprofile.sh" "sh $D/ftrace/ftrace-boot.sh")"

section "VM 5: memory debugging (kmemleak, allocinfo, slub_debug, page_owner, ...)"
vmx "$KDIR" "kmemleak=on page_owner=on slub_debug=FZPU debug_pagealloc=on sysctl.vm.mem_profiling=0" \
	sh "$(inner mem \
	"sh $D/mem/kmemleak.sh" \
	"sh $D/mem/allocinfo.sh" \
	"sh $D/mem/slab.sh" \
	"PAGE_OWNER_SORT=/work/page_owner_sort sh $D/mem/page_owner.sh" \
	"sh $D/mem/slub-debug.sh" \
	"sh $D/mem/debug-misc.sh" \
	"sh $D/mem/failslab.sh" \
	"sh $D/mem/memleak-bcc.sh" \
	"sh $D/mem/pagealloc.sh")"

section "VM 6: user-space leak tools, profiling"
vm sh "$(inner prof \
	"sh $D/mem/userspace-leaks.sh" \
	"sh $D/prof/perf.sh" \
	"sh $D/prof/bcc.sh" \
	"sh $D/prof/damon.sh" \
	"GETDELAYS=/work/getdelays sh $D/prof/pressure.sh" \
	"sh $D/bpftrace/oneliners.sh")"
[ -s /work/flamegraph-dd.svg ] && echo "flame graph: $(wc -c < /work/flamegraph-dd.svg) bytes"

section "VM 7: SystemTap"
vm sh "$D/stap/stap.sh"

section "QEMU gdbstub: gdb + vmlinux + scripts/gdb (lx-*)"
sh debug/gdbstub.sh
section "KDB and KGDB over a (virtual) serial line"
sh debug/kdb.sh
section "QEMU memory dump + drgn"
sh debug/crashdump.sh
section "VM 8: kexec and kdump"
vmx "$KDIR" "crashkernel=256M" sh "$D/debug/kdump.sh"
sh debug/kdump-analyze.sh /work/kdump.vmcore
section "done"
