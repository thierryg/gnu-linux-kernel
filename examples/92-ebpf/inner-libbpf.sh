#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# inner-libbpf.sh - runs in the VM: the libbpf CO-RE tools (XI.5).
set -u
E=/work/examples/92-ebpf
. $E/scripts/lib.sh
cd $E/libbpf
mount -t bpf bpf /sys/fs/bpf
iperf3 -s -D
sleep 0.5

sec "XI.5.1 execsnoop (tp_btf + ring buffer)"
x "(sleep 1; sh -c 'ls / >/dev/null; id -u >/dev/null'; /bin/true) & ./execsnoop/execsnoop -d 3"

sec "XI.5.2 vfslat (fentry/fexit histogram)"
x "(sleep 1; dd if=/dev/zero of=/dev/null bs=4k count=50000 2>/dev/null; dd if=/etc/services of=/dev/null bs=512 2>/dev/null) & ./vfslat/vfslat -c dd -d 3"

sec "XI.5.3 tcpbytes (fexit tcp_sendmsg + kprobe tcp_cleanup_rbuf)"
x "(sleep 1; iperf3 -c 127.0.0.1 -n 30M >/dev/null; iperf3 -c 127.0.0.1 -n 10M -R >/dev/null) & ./tcpbytes/tcpbytes 4"
x "(./tcpbytes/tcpbytes 3 >/dev/null &); sleep 1.5; bpftool perf show; bpftool link show | head -12"

sec "XI.5.4 ufunc (uprobe/uretprobe on a user binary)"
x "nm ufunc/ucalc | grep ' compute'"
x ./ufunc/ufunc ./ufunc/ucalc 6
x "(./ufunc/ufunc ./ufunc/ucalc 150 >/dev/null &); sleep 1; bpftool link show | grep -A2 uprobe; bpftool perf show | grep uprobe; sleep 1.5"

sec "XI.5.5 itertask (BPF task iterator)"
x "./itertask/itertask | head -12"
x "./itertask/itertask | wc -l"
x bpftool iter pin itertask/itertask.bpf.o /sys/fs/bpf/tasks
x "cat /sys/fs/bpf/tasks | grep -E 'TGID|bpftool|iperf3|sh ' | head -6"
x "bpftool link show | grep -A1 iter"
x rm /sys/fs/bpf/tasks

sec "XI.5.6 lsmdeny (BPF LSM) and cgdev (cgroup device policy)"
x "cat /sys/kernel/security/lsm 2>&1; zcat /proc/config.gz | grep -E 'CONFIG_(SECURITY|BPF_LSM|LSM)[= ]'"
x "echo top > /tmp/secret.txt; echo pub > /tmp/public.txt; cp /tmp/secret.txt /work/secret.txt"
x ./lsmdeny/lsmdeny /tmp/public.txt /tmp/secret.txt /work/secret.txt
x "(sleep 1; cat /tmp/secret.txt; echo cat rc=\$?) & (bpftool prog load lsmdeny/lsmdeny.bpf.o /sys/fs/bpf/lsm autoattach && sleep 2; bpftool prog show name deny_secret | head -2; bpftool link show | grep -A1 lsm; rm -f /sys/fs/bpf/lsm); wait"
x "bpftrace -l 'fentry:bpf_lsm_file_open' | wc -l"
x "./cgdev/cgdev /sys/fs/cgroup/devdemo 'head -c 4 /dev/null && echo /dev/null: ok; head -c 4 /dev/zero | od -An -c; echo rc=\$?'"
x "head -c 4 /dev/zero | od -An -c"
