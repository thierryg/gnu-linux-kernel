#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# inner-perf.sh - runs in the VM: overhead, run-time statistics, JIT, hardening,
# privileges (XI.8).
set -u
E=/work/examples/92-ebpf
. $E/scripts/lib.sh
cd $E
mount -t bpf bpf /sys/fs/bpf

sec "XI.8.1 probe overhead on a hot path (1-byte read() of /dev/zero)"
x sh scripts/overhead.sh ./user/bench

sec "XI.8.2 interpreter vs JIT"
x cat /proc/sys/net/core/bpf_jit_enable
x "echo 0 > /proc/sys/net/core/bpf_jit_enable; (bpftrace -e 'kprobe:vfs_read { @[comm] = count(); }' >/dev/null 2>&1 &); sleep 4; bpftool prog show | grep -B1 -A2 kprobe | head -4; ./user/bench; pkill -INT bpftrace; sleep 1; echo 1 > /proc/sys/net/core/bpf_jit_enable"
x "(bpftrace -e 'kprobe:vfs_read { @[comm] = count(); }' >/dev/null 2>&1 &); sleep 4; bpftool prog show | grep -B1 -A2 kprobe | head -4; ./user/bench; pkill -INT bpftrace; sleep 1"

sec "XI.8.3 run-time statistics: bpf_stats_enabled and an audit of loaded programs"
x cat /proc/sys/kernel/bpf_stats_enabled
x "(./libbpf/tcpbytes/tcpbytes 8 >/dev/null &); (./libbpf/vfslat/vfslat -d 8 >/dev/null &); sleep 2; (dd if=/dev/zero of=/dev/null bs=1k count=200000 2>/dev/null &); sh scripts/bpf-audit.sh 3"
x "echo 1 > /proc/sys/kernel/bpf_stats_enabled; sleep 1; bpftool prog show name vfs_read_exit | head -3; echo 0 > /proc/sys/kernel/bpf_stats_enabled"
sleep 4

sec "XI.8.4 JIT hardening (constant blinding)"
# Debian's bpftool has no disassembler: dump the raw JITed image and use objdump.
x bpftool prog load libbpf/verifier/idx_good.bpf.o /sys/fs/bpf/h0
x "./user/jitdump /sys/fs/bpf/h0 /tmp/h0.bin; objdump -D -b binary -mi386:x86-64 /tmp/h0.bin | grep -cE '^ +[0-9a-f]+:'"
x "objdump -D -b binary -mi386:x86-64 /tmp/h0.bin | grep -E '^ +[0-9a-f]+:' | head -30"
x "echo 2 > /proc/sys/net/core/bpf_jit_harden; bpftool prog load libbpf/verifier/idx_good.bpf.o /sys/fs/bpf/h2"
x "bpftool prog show pinned /sys/fs/bpf/h0 | tail -2 | head -1; bpftool prog show pinned /sys/fs/bpf/h2 | tail -2 | head -1"
x "./user/jitdump /sys/fs/bpf/h2 /tmp/h2.bin; objdump -D -b binary -mi386:x86-64 /tmp/h2.bin | grep -cE '^ +[0-9a-f]+:'"
x "objdump -D -b binary -mi386:x86-64 /tmp/h2.bin | grep -E '^ +[0-9a-f]+:' | grep -B2 -A2 -m2 'xor .*0x[0-9a-f]\\{6,\\},%r'"
x "echo 0 > /proc/sys/net/core/bpf_jit_harden; rm /sys/fs/bpf/h0 /sys/fs/bpf/h2"

sec "XI.8.5 Spectre and the verifier"
x "grep . /sys/devices/system/cpu/vulnerabilities/spectre_v1 /sys/devices/system/cpu/vulnerabilities/spectre_v2"

sec "XI.8.6 privileges: unprivileged BPF and capabilities"
x cat /proc/sys/kernel/unprivileged_bpf_disabled
x "setpriv --reuid=65534 --regid=65534 --clear-groups bpftool prog show 2>&1 | head -3"
x "setpriv --reuid=65534 --regid=65534 --clear-groups bpftrace -e 'BEGIN { exit(); }' 2>&1 | head -3"
x "setpriv --reuid=65534 --regid=65534 --clear-groups --inh-caps=+bpf,+perfmon --ambient-caps=+bpf,+perfmon bpftool prog show 2>&1 | head -2"
x "echo 0 > /proc/sys/kernel/unprivileged_bpf_disabled; echo rc=\$?"
x "echo 1 > /proc/sys/kernel/unprivileged_bpf_disabled; echo 0 > /proc/sys/kernel/unprivileged_bpf_disabled; echo rc=\$?; cat /proc/sys/kernel/unprivileged_bpf_disabled"
x "bpftool prog load libbpf/verifier/idx_good.bpf.o /sys/fs/bpf/k; grep '\\[bpf\\]' /proc/kallsyms | head -4"
x "setpriv --reuid=65534 --regid=65534 --clear-groups grep -c '\\[bpf\\]' /proc/kallsyms; setpriv --reuid=65534 --regid=65534 --clear-groups grep -m1 '\\[bpf\\]' /proc/kallsyms; rm /sys/fs/bpf/k"
