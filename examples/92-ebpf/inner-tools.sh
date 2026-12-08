#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# inner-tools.sh - runs in the VM: environment, bpftool, BTF, verifier (XI.1, XI.2).
set -u
E=/work/examples/92-ebpf
. $E/scripts/lib.sh
cd $E

sec "XI.1 environment"
x uname -r
x sh scripts/bpf-env.sh
x mount -t bpf bpf /sys/fs/bpf
x sh scripts/bpf-features.sh
x "bpftool btf dump file /sys/kernel/btf/vmlinux | grep -c \"DECL_TAG 'bpf_kfunc'\""
x "bpftool feature probe kernel | grep -E 'bpf_ringbuf_reserve|bpf_loop|bpf_get_current_task_btf' | head -6"

sec "XI.2 first program: hello (skeleton life cycle + bpf_printk)"
x "echo 1 > /sys/kernel/tracing/tracing_on; echo > /sys/kernel/tracing/trace"
x ./libbpf/hello/hello
x "grep -o 'execve #.*' /sys/kernel/tracing/trace | head -3"

sec "XI.2 bpftool prog/map: load, pin, inspect"
x bpftool prog load libbpf/verifier/null_good.bpf.o /sys/fs/bpf/null_good
x ls -l /sys/fs/bpf
x bpftool prog show pinned /sys/fs/bpf/null_good
x bpftool -p prog show pinned /sys/fs/bpf/null_good
x bpftool prog dump xlated pinned /sys/fs/bpf/null_good
x bpftool prog dump xlated pinned /sys/fs/bpf/null_good opcodes linum
x bpftool prog dump jited pinned /sys/fs/bpf/null_good
x "./user/jitdump /sys/fs/bpf/null_good /tmp/jit.bin; objdump -D -b binary -mi386:x86-64 /tmp/jit.bin | grep -E '^ +[0-9a-f]+:'"
x bpftool map show name counts
x bpftool map update name counts key 1 0 0 0 value 42 0 0 0 0 0 0 0
x bpftool map lookup name counts key 1 0 0 0
x bpftool map dump name counts
x "printf '%s' 'abcdefghijklmnopqrstuvwxyz0123456789abcdefghijklmnopqrstuvwxyz0123' > /tmp/pkt"
x bpftool prog run pinned /sys/fs/bpf/null_good data_in /tmp/pkt repeat 1000000
x bpftool map dump name counts
x rm /sys/fs/bpf/null_good

sec "XI.2 BTF"
x "bpftool btf list | head -4"
x "bpftool btf list | wc -l"
x "bpftool btf dump file /sys/kernel/btf/vmlinux format raw | grep -A6 \"STRUCT 'iphdr'\" | head -8"
x "bpftool btf dump file /sys/kernel/btf/vmlinux format c | grep -A16 '^struct iphdr {'"
x "bpftool btf dump file /sys/kernel/btf/vmlinux | grep -B1 -A3 \"FUNC 'bpf_task_from_pid'\" | head -8"
x ls -l /sys/kernel/btf/vmlinux /sys/kernel/btf/veth 2>/dev/null
x modprobe veth
x "bpftool btf dump file /sys/kernel/btf/veth | grep \"STRUCT 'veth_priv'\""

sec "XI.2 the verifier says no"
for p in null pkt idx; do
	x "bpftool prog load libbpf/verifier/${p}_bad.bpf.o /sys/fs/bpf/bad 2>&1 | grep -v '^libbpf: failed\\|^Error: failed\\|^libbpf: prog .*: failed to load'"
	x "bpftool prog load libbpf/verifier/${p}_good.bpf.o /sys/fs/bpf/${p}_good && bpftool prog show pinned /sys/fs/bpf/${p}_good | head -3; rm -f /sys/fs/bpf/${p}_good"
done
bpftool prog load libbpf/verifier/loop_bad.bpf.o /sys/fs/bpf/bad > /tmp/loop.log 2>&1
x "head -24 /tmp/loop.log"
x "grep -v '^libbpf: failed\\|^Error: failed' /tmp/loop.log | tail -n 8"
x "bpftool prog load libbpf/verifier/loop_good.bpf.o /sys/fs/bpf/loop_good && bpftool prog show pinned /sys/fs/bpf/loop_good | head -3; rm -f /sys/fs/bpf/loop_good"
x "bpftool -d prog load libbpf/verifier/idx_good.bpf.o /sys/fs/bpf/v 2>&1 | sed -n '/^0: R1=ctx/,/^processed/p' | grep -v mark_precise; rm -f /sys/fs/bpf/v"
