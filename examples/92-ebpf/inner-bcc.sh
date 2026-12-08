#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# inner-bcc.sh - runs in the VM: BCC tools (Debian package bpfcc-tools: names end in
# -bpfcc) on small workloads (XI.4). Skipped if the image has no BCC.
set -u
E=/work/examples/92-ebpf
. $E/scripts/lib.sh
cd /tmp
sec "XI.4 BCC tools"
if ! command -v execsnoop-bpfcc >/dev/null; then
	echo "BCC (bpfcc-tools) not installed in this image: skipped"
	exit 0
fi
modprobe null_blk nr_devices=1 gb=1
iperf3 -s -D
sleep 0.5
nprogs() { bpftool prog show 2>/dev/null | grep -c '^[0-9]'; }

# b SECS WORKLOAD FILTER TOOL [ARGS]: start TOOL, wait until it has loaded a BPF
# program (BCC compiles at start: this takes a while), run WORKLOAD, stop TOOL after
# SECS (0: TOOL stops by itself), print its output through FILTER. Stopping uses
# SIGTERM: a background job of a non-interactive shell ignores SIGINT, and Python keeps
# it ignored. Only streaming tools (their output is already printed) are given SECS.
b() {
	secs=$1 wl=$2 filt=$3
	shift 3
	if [ "$filt" = cat ]; then echo "\$ $*"; else echo "\$ $* | $filt"; fi
	n0=$(nprogs) t=0
	PYTHONUNBUFFERED=1 PYTHONPATH=$E/bcc "$@" > /tmp/bcc.out 2> /tmp/bcc.err &
	pid=$!
	while [ "$(nprogs)" -le "$n0" ] && [ $t -lt 180 ] && kill -0 $pid 2>/dev/null; do
		sleep 1
		t=$((t + 1))
	done
	echo "  [attached after ${t} s; workload: $wl]"
	sleep 1
	sh -c "$wl" >/dev/null 2>&1
	if [ "$secs" -gt 0 ]; then
		sleep "$secs"
		kill -TERM $pid 2>/dev/null
	fi
	wait $pid
	sh -c "$filt" < /tmp/bcc.out
	[ -s /tmp/bcc.out ] || grep -vE 'warning|^ |^In file|note:' /tmp/bcc.err | tail -5
}

x "ls /usr/sbin/*-bpfcc | wc -l"
x "ls /usr/sbin/*-bpfcc | sed 's|.*/||; s|-bpfcc||' | tr '\n' ' ' | fold -w 88 -s; echo"
x "dpkg -s python3-bpfcc | grep Version"
x "ls -d /lib/modules/\$(uname -r)/build; ls /sys/kernel/kheaders.tar.xz 2>&1"

sec "XI.4.2 without and with -fms-extensions"
x "biolatency-bpfcc 1 1 2>&1 | grep -E 'error:|Exception' | head -4"
x "s=\$(date +%s); PYTHONPATH=$E/bcc biolatency-bpfcc 1 1 2>&1 | grep -vE '^ +[0-9]+ -> [0-9]+ +: 0 '; echo elapsed \$((\$(date +%s) - s)) s"

sec "XI.4.2 tools"
b 3 "sh -c 'ls / >/dev/null; id -u'; /bin/true" "grep -vE ' (bpftool|grep|sleep) '" \
	execsnoop-bpfcc
b 3 "cat /etc/hostname; ls /nonexistent" cat opensnoop-bpfcc -n cat
b 0 "dd if=/dev/nullb0 of=/dev/null bs=4k count=5000 iflag=direct" \
	"grep -vE '^ +[0-9]+ -> [0-9]+ +: 0 '" biolatency-bpfcc 6 1
b 3 "iperf3 -c 127.0.0.1 -n 2M; nc -z 127.0.0.1 5201" cat tcpconnect-bpfcc
b 3 "iperf3 -c 127.0.0.1 -n 4M" cat tcplife-bpfcc
b 0 "stress-ng --cpu 4 --timeout 2 -q" "grep -vE '^ +[0-9]+ -> [0-9]+ +: 0 '" \
	runqlat-bpfcc 6 1
b 0 "dd if=/dev/zero of=/tmp/f bs=1M count=20 conv=fsync" "grep -v '^$' | tail -16" \
	offcputime-bpfcc -K 5
b 0 "dd if=/dev/urandom of=/dev/null bs=1M count=100" "grep -v '^$' | tail -12" \
	profile-bpfcc -K -F 99 5
b 0 "ls -R /usr/share/doc" "head -14" funccount-bpfcc -d 5 'vfs_*'
b 0 "dd if=/dev/zero of=/dev/null bs=4k count=20000" \
	"grep -vE '^ +[0-9]+ -> [0-9]+ +: 0 '" funclatency-bpfcc -d 5 -u vfs_read
b 3 "cat /etc/services" "grep -E 'PID|cat'" \
	trace-bpfcc 't:syscalls:sys_enter_openat "%s", args->filename'
b 0 "dd if=/etc/services of=/dev/null bs=512" "grep -vE '^ +[0-9]+ -> [0-9]+ +: 0 '" \
	argdist-bpfcc -d 5 -i 5 -n 1 -H \
	'p::vfs_read(struct file *f, char *b, size_t count):size_t:count'
b 0 "ls -lR /usr/lib/python3" "tail -26" stackcount-bpfcc -D 5 -K kmem_cache_free
b 0 "python3 -c 'import time; l=[bytearray(4096) for i in range(2000)]; time.sleep(3)'" \
	"head -24" memleak-bpfcc 5 1
