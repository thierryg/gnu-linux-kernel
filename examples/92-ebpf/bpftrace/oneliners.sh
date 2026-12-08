#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# oneliners.sh - run bpftrace one-liners against small workloads (inside the lab VM).
# ol N 'description' 'workload or -' 'program' [max output lines]
#   workload "-": no -c; the program ends itself (exit() or an interval probe).
#   otherwise: bpftrace -c 'sh /work/wl.sh' runs the workload once the probes are attached and
#   prints the maps when it exits (cpid = its pid; "exec cmd" keeps that pid).
set -u
MAXL=${MAXL:-22}
ol() {
	n=$1 desc=$2 wl=$3 prog=$4 max=${5:-$MAXL}
	echo
	echo "### $n. $desc"
	if [ "$wl" = - ]; then
		printf '$ bpftrace -e %s\n' "'$prog'"
		timeout -s INT 20 bpftrace -e "$prog" > /tmp/ol.out 2>&1
	else
		# bpftrace -c does not use a shell: the workload goes into a script
		# run by sh (9p ignores chmod +x here); "exec cmd" keeps cpid = cmd's pid.
		printf '#!/bin/sh\n%s\n' "$wl" > /work/wl.sh
		printf '$ cat /work/wl.sh\n%s\n' "$wl"
		printf '$ bpftrace -e %s -c "sh /work/wl.sh"\n' "'$prog'"
		timeout -s INT 30 bpftrace -e "$prog" -c "/bin/sh /work/wl.sh" > /tmp/ol.out 2>&1
	fi
	echo "[exit $?]" >> /tmp/ol.out
	grep -v '^$' /tmp/ol.out | head -n "$max"
	[ "$(grep -vc '^$' /tmp/ol.out)" -gt "$max" ] &&
		echo "... ($(grep -vc '^$' /tmp/ol.out) lines in total)"
	return 0
}

ol 1 'Hello world, date with strftime(), then exit' - \
 'BEGIN { printf("hello from pid %d at %s\n", pid, strftime("%Y-%m-%d %H:%M:%S", nsecs)); exit(); }'

ol 2 'System calls by process name' 'find /usr/share/doc -name nothing' \
 'tracepoint:raw_syscalls:sys_enter { @[comm] = count(); }' 8

ol 3 'System calls by name for the traced command only (wildcard probe, probe builtin)' \
 'exec ls -l /etc >/dev/null' \
 'tracepoint:syscalls:sys_enter_* /pid == cpid/ { @[probe] = count(); }' 12

ol 4 'Size histogram of successful read() returns (power-of-2 buckets)' \
 'exec cat /usr/share/common-licenses/GPL-3 /etc/services >/dev/null' \
 'tracepoint:syscalls:sys_exit_read /pid == cpid && args.ret > 0/ { @bytes = hist(args.ret); }'

ol 5 'Files opened, with process name' 'exec cat /etc/hostname /etc/os-release >/dev/null' \
 'tracepoint:syscalls:sys_enter_openat /pid == cpid/ { printf("%-6d %-8s %s\n", pid, comm, str(args.filename)); }'

ol 6 'New programs (execve) with their parent pid' 'ls / >/dev/null; date >/dev/null; uname' \
 'tracepoint:syscalls:sys_enter_execve { printf("%-6d %-6d %s\n", pid, curtask->real_parent->tgid, str(args.filename)); }'

ol 7 'Outgoing TCP connects (kprobe + kretprobe return value)' \
 'for p in 5201 5202; do nc -z -w1 127.0.0.1 $p; done' \
 'kprobe:tcp_v4_connect { @sk[tid] = arg0; } kretprobe:tcp_v4_connect /@sk[tid]/ { printf("%s pid %d tcp_v4_connect() = %d\n", comm, pid, retval); delete(@sk, tid); }'

ol 8 'Scheduler run-queue latency (wakeup -> on CPU), usecs' 'stress-ng --cpu 4 --timeout 2 -q' \
 'tracepoint:sched:sched_wakeup { @q[args.pid] = nsecs; } tracepoint:sched:sched_switch /@q[args.next_pid]/ { @usecs = hist((nsecs - @q[args.next_pid]) / 1000); delete(@q, args.next_pid); } END { clear(@q); }'

ol 9 'Block I/O size by type (R/W, sync...) on null_blk' \
 'dd if=/dev/zero of=/dev/nullb0 bs=64k count=200 oflag=direct 2>/dev/null; dd if=/dev/nullb0 of=/dev/null bs=4k count=500 iflag=direct 2>/dev/null' \
 'tracepoint:block:block_rq_issue { @[args.rwbs] = hist(args.bytes); }'

ol 10 'Block I/O latency (issue -> complete), usecs' \
 'dd if=/dev/nullb0 of=/dev/null bs=4k count=2000 iflag=direct 2>/dev/null' \
 'tracepoint:block:block_rq_issue { @s[args.dev, args.sector] = nsecs; } tracepoint:block:block_rq_complete /@s[args.dev, args.sector]/ { @us = hist((nsecs - @s[args.dev, args.sector]) / 1000); delete(@s, (args.dev, args.sector)); } END { clear(@s); }'

ol 11 'Page faults by process (software event)' 'stress-ng --vm 1 --vm-bytes 32M --timeout 1 -q' \
 'software:page-faults:1 { @[comm] = count(); }' 8

ol 12 'kmalloc() bytes by kernel call stack (top 2)' 'ls -R /usr/lib/python3 >/dev/null' \
 'tracepoint:kmem:kmalloc { @[kstack(3)] = sum(args.bytes_alloc); } END { print(@, 2); clear(@); }' 14

ol 13 'vfs_read() latency with kprobe/kretprobe, nsecs' \
 'exec dd if=/dev/zero of=/dev/null bs=4k count=20000 2>/dev/null' \
 'kprobe:vfs_read /pid == cpid/ { @s[tid] = nsecs; } kretprobe:vfs_read /@s[tid]/ { @ns = hist(nsecs - @s[tid]); delete(@s, tid); } END { clear(@s); }'

ol 14 'Same with fentry/fexit and typed arguments: count -> bytes returned' \
 'exec dd if=/dev/zero of=/dev/null bs=16k count=2000 2>/dev/null' \
 'fexit:vfs_read /pid == cpid/ { @[args.count, retval] = count(); }'

ol 15 'Packet drop reasons (skb:kfree_skb, enum skb_drop_reason)' \
 'nc -z -w1 127.0.0.1 9 ; echo x | nc -u -w1 127.0.0.1 9; ping -c2 -W1 -i0.2 127.0.0.1 >/dev/null' \
 'tracepoint:skb:kfree_skb { @[args.reason] = count(); }'

ol 16 'Context switches per CPU, printed every second' - \
 'tracepoint:sched:sched_switch { @[cpu] = count(); } interval:s:1 { time("%H:%M:%S\n"); print(@); clear(@); if (++@n == 2) { exit(); } } END { clear(@n); }'

ol 17 'Signals sent (sender -> target)' 'sleep 5 & kill -TERM $!; wait; true' \
 'tracepoint:signal:signal_generate /args.sig != 17/ { printf("%s(%d) -> %s(%d) sig %d result %d\n", comm, pid, args.comm, args.pid, args.sig, args.result); }'

ol 18 'CPU profile: on-CPU kernel stacks at 99 Hz for the command (top 3)' \
 'exec dd if=/dev/urandom of=/dev/null bs=1M count=200 2>/dev/null' \
 'profile:hz:99 /pid == cpid/ { @[kstack(4)] = count(); } END { print(@, 3); clear(@); }' 22

ol 19 'Syscall rate with interval and count()' - \
 'tracepoint:raw_syscalls:sys_enter { @n = count(); } interval:ms:500 { print(@n); clear(@n); if (++@i == 3) { exit(); } } END { clear(@i); }'

ol 20 'Hardware event: instructions per command (sampled every 1M)' \
 'stress-ng --cpu 1 --timeout 1 -q' \
 'hardware:instructions:1000000 { @[comm] = count(); }' 8

ol 21 'fentry with string argument (do_sys_openat2)' 'exec cat /etc/hostname >/dev/null' \
 'fentry:do_sys_openat2 /pid == cpid/ { printf("%s: %s flags=0x%x\n", comm, str(uptr(args.filename)), args.how->flags); }'

ol 22 'Raw tracepoint (no argument formatting: arg0..argN)' - \
 'rawtracepoint:sched_switch { @[cpu] = count(); } interval:s:1 { exit(); }'

ol 23 'uprobe on libc malloc(): size histogram for one command' 'exec ls /usr/bin >/dev/null' \
 'uprobe:/lib/x86_64-linux-gnu/libc.so.6:malloc /pid == cpid/ { @size = hist(arg0); }'

ol 24 'uretprobe: return value of libc getenv() for a command' 'exec env -i HOME=/root sh -c "echo \$HOME" >/dev/null' \
 'uprobe:/lib/x86_64-linux-gnu/libc.so.6:getenv /pid == cpid/ { @name[tid] = arg0; } uretprobe:/lib/x86_64-linux-gnu/libc.so.6:getenv /@name[tid]/ { printf("getenv(%s) = %s\n", str(@name[tid]), retval ? str(retval) : "NULL"); delete(@name, tid); }' 10

ol 25 'TCP send sizes (kprobe argument arg2 = size)' \
 'iperf3 -c 127.0.0.1 -n 8M >/dev/null' \
 'kprobe:tcp_sendmsg /comm == "iperf3"/ { @bytes = hist(arg2); }'

ol 26 'Kernel structures via BTF: destination of tcp_sendmsg (struct sock)' \
 'iperf3 -c 127.0.0.1 -n 1M >/dev/null' \
 'fentry:tcp_sendmsg { $c = args.sk->__sk_common; @[ntop($c.skc_daddr), $c.skc_dport] = count(); }'

ol 27 'Tuples and stats(): read() sizes per (comm, pid)' 'exec cat /etc/services /etc/passwd > /dev/null' \
 'tracepoint:syscalls:sys_exit_read /args.ret > 0 && pid == cpid/ { @[comm, pid] = stats(args.ret); @mm[comm] = min(args.ret); @mx[comm] = max(args.ret); @av[comm] = avg(args.ret); }'

ol 28 'Soft IRQ time by vector, usecs (lhist)' 'ping -c 20 -i 0.01 127.0.0.1 >/dev/null' \
 'tracepoint:irq:softirq_entry { @s[cpu] = nsecs; } tracepoint:irq:softirq_exit /@s[cpu]/ { @us[args.vec] = lhist((nsecs - @s[cpu]) / 1000, 0, 50, 10); delete(@s, cpu); } END { clear(@s); }' 30

ol 29 'Who calls schedule_timeout()? (kernel stacks, top 2)' 'sleep 0.5' \
 'kprobe:schedule_timeout { @[kstack(4), comm] = count(); } END { print(@, 2); clear(@); }' 14

ol 30 'Process lifetimes (fork -> exit), ms' 'for i in 1 2 3; do sleep 0.1; done' \
 'tracepoint:sched:sched_process_fork { @b[args.child_pid] = nsecs; } tracepoint:sched:sched_process_exit /@b[args.pid]/ { printf("%-6d %-8s %d ms\n", args.pid, args.comm, (nsecs - @b[args.pid]) / 1000000); delete(@b, args.pid); } END { clear(@b); }'

ol 31 'Kernel watchpoint: who writes the variable jiffies_64? (first hit)' - \
 "watchpoint:0x$(grep ' jiffies_64$' /proc/kallsyms | cut -d' ' -f1):8:w { printf(\"%s\n\", kstack(3)); exit(); }"

ol 32 'cgroup and kernel structures: syscalls per cgroup id' 'exec ls >/dev/null' \
 'tracepoint:raw_syscalls:sys_enter /pid == cpid/ { @[cgroup, cgroup_path(cgroup)] = count(); }'
