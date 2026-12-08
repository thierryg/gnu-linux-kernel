#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# inner-scx.sh - runs in the VM: sched_ext with the scx_mini BPF scheduler (XI.7).
set -u
E=/work/examples/92-ebpf
. $E/scripts/lib.sh
cd $E

sec "XI.7 sched_ext"
x ls /sys/kernel/sched_ext
x cat /sys/kernel/sched_ext/state
x "grep -i ext /proc/self/sched | head -3; echo policy: \$(chrt -p \$\$)"
x "(./scx/scx_mini 4 > /tmp/scx.out 2>&1 &) ; sleep 1.5; cat /sys/kernel/sched_ext/state /sys/kernel/sched_ext/root/ops /sys/kernel/sched_ext/enable_seq; bpftool struct_ops show; bpftool prog show | grep -A1 struct_ops | head -12; stress-ng --cpu 4 --timeout 1 -q; sleep 2.5; cat /tmp/scx.out; cat /sys/kernel/sched_ext/state"
x "dmesg | grep sched_ext | tail -3"
x "(./scx/scx_mini 6 > /tmp/scx.out 2>&1 &) ; sleep 2; /opt/venv/bin/drgn -q -s /opt/linux/vmlinux /opt/linux/tools/sched_ext/scx_show_state.py 2>&1 | head -20; sleep 5"
x "(./scx/scx_mini 15 stall > /tmp/scx2.out 2>&1 &) ; sleep 1.5; cat /sys/kernel/sched_ext/state; stress-ng --cpu 4 --timeout 6 -q; sleep 1; cat /tmp/scx2.out; cat /sys/kernel/sched_ext/state"
x "dmesg | grep -A3 sched_ext | tail -8"
x "/tmp/scxbuild/build/bin/scx_simple -f > /tmp/simple.out 2>&1 & sleep 2; cat /sys/kernel/sched_ext/root/ops; kill -INT \$!; wait; tail -3 /tmp/simple.out"
