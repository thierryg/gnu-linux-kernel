#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# latency.sh - per-layer cost of sending and receiving one 1024-byte
#              message, UDP and TCP, ns1 -> ns2 over vnic (topo.sh up vnic):
#              the 2007 table, redone with bpftrace on 7.3.
#
#   latency.sh USERPROG_DIR [COUNT] [PROTOCOLS]   (default: 2000 "udp tcp")
#
# TX stages are timestamped per thread (the sending thread runs the whole
# path down to the driver); RX stages are keyed by the skb address (the
# frame crosses softirq and process context). Only frames of 1000 bytes
# or more are followed, to ignore TCP ACKs. "copy" is, for TCP, the time
# spent in skb_copy_datagram_iter(); for UDP, from the return of
# __skb_recv_udp() to the return of udp_recvmsg() (copy_linear_skb() is
# inline, and _copy_to_iter() cannot be probed). Every probe adds its own
# cost: compare the send() times with and without tracing.
set -eu
U=$1
N=${2:-2000}
PROTOS=${3:-udp tcp}

bt() {	# bt L4_TX L4_RX DEQUEUE_PROBE SKB_ARG COPY_END: print the program
cat <<EOF
tracepoint:syscalls:sys_enter_sendto /comm == "udplat"/ { @t0[tid] = nsecs; }
kprobe:$1 /@t0[tid]/ { @t1[tid] = nsecs; }
kprobe:ip_local_out /@t1[tid]/ { @t2[tid] = nsecs; }
kprobe:__dev_queue_xmit /@t2[tid]/ { @t3[tid] = nsecs; }
kprobe:vnic_xmit {
	if (((struct sk_buff *)arg0)->len >= 1000) { @x[arg0] = nsecs; }
	if (@t3[tid]) { @t4[tid] = nsecs; }
}
tracepoint:syscalls:sys_exit_sendto /@t4[tid]/ {
	@a_sock = sum(@t1[tid] - @t0[tid]); @a_l4 = sum(@t2[tid] - @t1[tid]);
	@a_ip = sum(@t3[tid] - @t2[tid]); @a_qdisc = sum(@t4[tid] - @t3[tid]);
	@a_drv = sum(nsecs - @t4[tid]); @a_n = count();
}
tracepoint:syscalls:sys_exit_sendto { delete(@t0[tid]); delete(@t1[tid]);
	delete(@t2[tid]); delete(@t3[tid]); delete(@t4[tid]); }

kprobe:gro_receive_skb /@x[arg1]/ {
	@b_irq = sum(nsecs - @x[arg1]); @g[arg1] = nsecs; delete(@x[arg1]);
}
kprobe:ip_local_deliver /@g[arg0]/ {
	@b_l3 = sum(nsecs - @g[arg0]); @i[arg0] = nsecs; delete(@g[arg0]);
}
kprobe:$2 /@i[arg0]/ {
	@b_in = sum(nsecs - @i[arg0]); @l[arg0] = nsecs; delete(@i[arg0]);
}
$3 {
	@b_sock = sum(nsecs - @l[$4]); @r[tid] = nsecs; delete(@l[$4]);
}
$5 /@r[tid]/ {
	@b_copy = sum(nsecs - @r[tid]); @b_n = count(); delete(@r[tid]);
}
END {
	\$n = (uint64)@a_n; \$m = (uint64)@b_n;
	if (\$n == 0) { \$n = 1; } if (\$m == 0) { \$m = 1; }
	printf("TX samples %d: socket %d ns, L4 %d ns, IP %d ns, qdisc %d ns, ",
	       \$n, (uint64)@a_sock / \$n, (uint64)@a_l4 / \$n, (uint64)@a_ip / \$n,
	       (uint64)@a_qdisc / \$n);
	printf("driver+return %d ns\n", (uint64)@a_drv / \$n);
	printf("RX samples %d: IRQ+NAPI %d ns, GRO+IP %d ns, LOCAL_IN %d ns, ",
	       \$m, (uint64)@b_irq / \$m, (uint64)@b_l3 / \$m, (uint64)@b_in / \$m);
	printf("L4+wakeup %d ns, copy %d ns\n", (uint64)@b_sock / \$m,
	       (uint64)@b_copy / \$m);
	clear(@t0); clear(@t1); clear(@t2); clear(@t3); clear(@t4); clear(@x);
	clear(@g); clear(@i); clear(@l); clear(@r);
	clear(@a_sock); clear(@a_l4); clear(@a_ip); clear(@a_qdisc); clear(@a_drv);
	clear(@a_n); clear(@b_irq); clear(@b_l3); clear(@b_in); clear(@b_sock);
	clear(@b_copy); clear(@b_n);
}
EOF
}

one() {	# one udp|tcp
	# the reader takes the skb: TCP copies from it in skb_copy_datagram_iter(),
	# UDP dequeues it with __skb_recv_udp() then copy_linear_skb() (inline)
	if [ "$1" = tcp ]; then F=-T L4TX=tcp_sendmsg L4RX=tcp_v4_rcv P=7201
		DQ="kprobe:skb_copy_datagram_iter /@l[arg0]/" K=arg0
		CE=kretprobe:skb_copy_datagram_iter
	else F= L4TX=udp_sendmsg L4RX=udp_rcv P=7202
		DQ="kretprobe:__skb_recv_udp /@l[retval]/" K=retval
		CE=kretprobe:udp_recvmsg; fi
	D=$(cat /sys/module/vnic/parameters/irq_delay_us)
	echo "== $1, $N x 1024 bytes, 1 per ms, vnic irq_delay_us=$D =="
	echo "-- without tracing (user-space timing of the system calls)"
	ip netns exec ns2 $U/udplat -s $F -p $P -n "$N" > /tmp/lat.rx &
	sleep 0.3
	ip netns exec ns1 $U/udplat -c 10.9.0.2 $F -p $P -n "$N"
	wait; cat /tmp/lat.rx
	echo "-- with bpftrace (per-layer averages)"
	bt $L4TX $L4RX "$DQ" $K $CE > /tmp/lat.bt
	ip netns exec ns2 $U/udplat -s $F -p $P -n "$N" > /tmp/lat.rx &
	sleep 0.3
	bpftrace -q /tmp/lat.bt -c "ip netns exec ns1 $U/udplat -c 10.9.0.2 $F -p $P -n $N" |
		grep -E '^(TX|RX) samples|send\(\)'
	wait; cat /tmp/lat.rx
}

for p in $PROTOS; do one $p; done
rm -f /tmp/lat.bt /tmp/lat.rx
