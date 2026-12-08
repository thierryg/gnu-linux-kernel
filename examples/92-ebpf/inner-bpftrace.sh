#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# inner-bpftrace.sh - runs in the VM: bpftrace listing, debug output, .bt scripts and
# the one-liners (XI.3).
set -u
E=/work/examples/92-ebpf
. $E/scripts/lib.sh
cd $E
B=$E/bpftrace
modprobe null_blk nr_devices=1 gb=1
iperf3 -s -D
sleep 0.5

sec "XI.3 bpftrace --info / -l"
x bpftrace --version
x "bpftrace --info 2>&1 | grep -E 'Kernel|btf|kfunc|fentry|uprobe_multi|kprobe_multi|ringbuf|JIT|get_func_ip|Supported|lsm|iter' | head -30"
x "bpftrace -l 'tracepoint:*' | wc -l"
x "bpftrace -l 'kprobe:*' | wc -l"
x "bpftrace -l 'fentry:*' | wc -l"
x "bpftrace -l 'rawtracepoint:*' | wc -l"
x "bpftrace -l 'software:*'"
x "bpftrace -l 'hardware:*' | head -4"
x "bpftrace -l 'tracepoint:sched:sched_s*'"
x "bpftrace -lv 'tracepoint:sched:sched_switch'"
x "bpftrace -lv 'fentry:vfs_read'"
x "bpftrace -l 'uprobe:/lib/x86_64-linux-gnu/libc.so.6:mall*'"
x "bpftrace -l 'usdt:/lib/x86_64-linux-gnu/libc.so.6:*' | wc -l"
x "bpftrace -l 'usdt:/usr/bin/python3*:*' 2>/dev/null | head -5; readelf -n /usr/bin/python3 | grep -c stapsdt"

sec "XI.3 bpftrace -d / -v: what bpftrace generates"
x "bpftrace -d ast -e 'kprobe:vfs_read /comm == \"dd\"/ { @[pid] = count(); }' --dry-run 2>&1 | head -30"
x "bpftrace -v -e 'kprobe:vfs_read /comm == \"dd\"/ { @[pid] = count(); } interval:ms:100 { exit(); }' 2>&1 | grep -v '^$' | head -30"
x "bpftrace --emit-elf /tmp/bt.o -e 'kprobe:vfs_read /comm == \"dd\"/ { @[pid] = count(); }' 2>&1 | tail -2; llvm-objdump -d --no-show-raw-insn /tmp/bt.o | head -40"
x "bpftrace -d verifier -e 'kprobe:vfs_read { @[pid] = count(); } interval:ms:100 { exit(); }' 2>&1 | grep -E 'processed|verification time|stack depth' | head"

sec "XI.3 bpftrace scripts"
# bt SCRIPT 'workload' [ARGS...]: run SCRIPT with -c so that the workload starts only
# once the probes are attached; maps are printed when the workload ends.
bt() {
	scr=$1 wl=$2
	shift 2
	printf '#!/bin/sh\n%s\n' "$wl" > /work/wl.sh
	printf '$ cat /work/wl.sh\n%s\n' "$wl"
	echo "\$ bpftrace bpftrace/$scr $* -c 'sh /work/wl.sh'"
	timeout -s INT 40 bpftrace $B/$scr "$@" -c "/bin/sh /work/wl.sh" > /tmp/bt.out 2>&1
	echo "[exit $?]" >> /tmp/bt.out
	grep -v '^$' /tmp/bt.out | head -n "${MAXL:-40}"
}
mkdir -p /work/bt
MAXL=30 bt syscount.bt 'ls -R /usr/share/doc >/dev/null'
MAXL=20 bt opensnoop.bt 'cat /etc/hostname /etc/machine-id >/dev/null; ls /nonexistent 2>/dev/null; true'
bt execsnoop.bt 'sh -c "uname -r; id -un" >/dev/null; env LANG=C date +%Y >/dev/null'
bt runqlat.bt 'stress-ng --cpu 4 --timeout 2 -q'
bt biolatency.bt 'dd if=/dev/nullb0 of=/dev/null bs=4k count=5000 iflag=direct 2>/dev/null; dd if=/dev/zero of=/dev/nullb0 bs=1M count=50 oflag=direct 2>/dev/null'
bt tcpconnect.bt 'nc -z -w1 127.0.0.1 5201; nc -z -w1 127.0.0.1 22; nc -z -w1 10.255.255.1 80; true'
bt tcplife.bt 'iperf3 -c 127.0.0.1 -n 4M >/dev/null; sleep 0.5'
MAXL=45 bt vfsread.bt 'dd if=/dev/zero of=/dev/null bs=64k count=5000 2>/dev/null; cat /etc/services > /dev/null'
MAXL=30 bt offcputime.bt 'dd if=/dev/zero of=/work/bt/f bs=1M count=20 conv=fsync 2>/dev/null; sleep 0.3' 0
MAXL=45 bt kmalloc.bt 'ls -lR /usr/lib/python3 >/dev/null 2>&1'
MAXL=30 bt pagefaults.bt 'stress-ng --vm 1 --vm-bytes 64M --timeout 1 -q' stress-ng-vm
bt dropwatch.bt 'nc -z -w1 127.0.0.1 9; echo x | nc -u -w1 127.0.0.1 9; ping -c 2 -W 1 -t 1 -M do -s 2000 127.0.0.1 >/dev/null 2>&1; true'
bt signals.bt 'sleep 30 & P=$!; kill -USR1 $P; sleep 0.1; kill -TERM $P; kill -0 1; timeout -s HUP 0.2 sleep 5; true'
bt oomkill.bt 'sleep 300 & sleep 0.2; echo 1000 > /proc/$!/oom_score_adj; echo f > /proc/sysrq-trigger; sleep 0.5'
x "dmesg | grep -iE 'Killed process' | tail -1"
bt ctxswitch.bt 'stress-ng --cpu 2 --timeout 2.5 -q'
x "bpftrace $B/ucalc.bt $E/libbpf/ufunc/ucalc -c '$E/libbpf/ufunc/ucalc 4' | grep -v '^\$'"
bt btfstruct.bt 'sleep 0.25; sh -c "sleep 0.1"'

sec "XI.3 one-liners"
cd $E
x "MAXL=22 sh $B/oneliners.sh"
