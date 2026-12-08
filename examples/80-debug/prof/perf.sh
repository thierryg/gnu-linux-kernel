#!/bin/sh
# perf.sh - perf on the lab kernel: counting, sampling with kernel call
# graphs, annotate, top, sched, lock contention, trace, probe, flame graph.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
D=$(cd "$(dirname "$0")/.." && pwd)
run() { echo "\$ $*"; "$@"; }
cd /tmp
run perf version
run cat /proc/sys/kernel/perf_event_paranoid /proc/sys/kernel/kptr_restrict

echo "== perf stat: counters for one command"
run perf stat -e task-clock,context-switches,cpu-migrations,page-faults,cycles,instructions \
	-- dd if=/dev/zero of=/dev/null bs=4k count=200000 status=none
echo "== perf stat -a: system wide, by syscall tracepoint"
run perf stat -a -e 'syscalls:sys_enter_read,syscalls:sys_enter_write,sched:sched_switch' \
	-- sleep 1

echo "== perf record -g: where does the kernel spend time? (kernel call graphs)"
run perf record -q -g -o perf.data -- dd if=/dev/urandom of=/dev/null bs=64k count=3000 status=none
echo "\$ perf report --stdio --no-children --sort sym | grep -v '^$' | head -40"
perf report -i perf.data --stdio --no-children --sort sym 2>/dev/null | grep -v '^$' | head -40
echo "\$ perf report --stdio --children --sort sym -g none | grep '%' | head -12"
perf report -i perf.data --stdio --children --sort sym -g none 2>/dev/null | grep '%' | head -12
top=$(perf report -i perf.data --stdio --no-children --sort sym -g none 2>/dev/null \
	| awk '/%/ && /\[k\]/ { print $NF; exit }')
echo "\$ perf annotate --stdio --no-source -k vmlinux -s $top   (hottest instructions)"
timeout 120 perf annotate -i perf.data --stdio --no-source -k /opt/linux/vmlinux -s "$top" \
	2>/dev/null > annotate.txt || true
sed -n '1,2p' annotate.txt
grep -E '^ +[0-9.]+ :' annotate.txt | sort -rn | head -8

echo "== flame graph: perf script -> folded stacks -> SVG"
perf script -i perf.data 2>/dev/null | python3 "$D/prof/flamegraph.py" --collapse > dd.folded
echo "\$ sort -k2 -n dd.folded | tail -3 | cut -c1-200"
awk '{print $NF, $0}' dd.folded | sort -n | tail -3 | cut -d' ' -f2- | cut -c1-200
python3 "$D/prof/flamegraph.py" dd.folded > /work/flamegraph-dd.svg
echo "\$ ls -l /work/flamegraph-dd.svg"; wc -c < /work/flamegraph-dd.svg


echo "== perf sched: scheduler latency of a workload"
run perf sched record -q -o sched.data -- sh -c 'for i in $(seq 20); do sleep 0.01; done'
echo "\$ perf sched latency -i sched.data | head -12"
perf sched latency -i sched.data 2>/dev/null | head -12

echo "== perf lock contention -b (BPF-based, no lockdep needed)"
perf lock contention -b -a -- sh -c 'for i in 1 2 3 4; do (ls -R /usr > /dev/null 2>&1 &); done; sleep 1' \
	2>&1 | head -12 || true

echo "== perf trace: strace-like, through tracepoints (no ptrace)"
run perf trace -s -- cat /etc/hostname
echo "\$ perf trace -e openat -- cat /etc/hostname"
perf trace -e openat -- cat /etc/hostname 2>&1 | head -6

echo "== perf probe: dynamic probes with source lines (vmlinux DWARF)"
run perf probe -k /opt/linux/vmlinux -L do_sys_openat2 | head -14
echo "\$ perf probe -k vmlinux -a 'do_sys_openat2 dfd filename:string'"
timeout 120 perf probe -q -k /opt/linux/vmlinux -a 'do_sys_openat2 dfd filename:string' || true
run perf record -q -e 'probe:do_sys_openat2' -o probe.data -- cat /etc/hostname || true
perf script -i probe.data 2>/dev/null | head -4
perf probe -q -d 'probe:*' 2>/dev/null || true

echo "== perf mem / c2c need PEBS/IBS memory sampling: usually absent in a VM"
perf mem record -o mem.data -- true 2>&1 | head -2 || true
