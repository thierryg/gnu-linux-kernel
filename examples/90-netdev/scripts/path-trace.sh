#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# path-trace.sh - show the real TX and RX paths of one ICMP echo exchange
#                 between ns1 and ns2 (topo.sh up vnic), two ways:
#   1. ftrace "function" tracer restricted to the stack's main functions
#      (functions that are not traceable were inlined or are static);
#   2. bpftrace kernel stacks at the driver's xmit and at icmp_rcv().
#
#   path-trace.sh [DST]       (default 10.9.0.2, ping sent from ns1)
set -eu
DST=${1:-10.9.0.2}
T=/sys/kernel/tracing
[ -d $T/events ] || mount -t tracefs nodev $T

FUNCS="ping_v4_sendmsg ip_push_pending_frames ip_send_skb ip_local_out
__ip_local_out ip_output ip_finish_output __ip_finish_output ip_finish_output2
neigh_output neigh_resolve_output __dev_queue_xmit __dev_xmit_skb sch_direct_xmit
dev_hard_start_xmit xmit_one dev_queue_xmit_nit vnic_xmit vnic_irq
__napi_schedule net_rx_action __napi_poll vnic_poll eth_type_trans
gro_receive_skb dev_gro_receive inet_gro_receive napi_complete_done
netif_receive_skb_list_internal __netif_receive_skb_list_core
__netif_receive_skb_core ip_list_rcv ip_sublist_rcv ip_rcv ip_rcv_core
ip_rcv_finish_core ip_route_input_noref ip_local_deliver
ip_local_deliver_finish ip_protocol_deliver_rcu icmp_rcv icmp_echo icmp_reply
ping_rcv"

ip netns exec ns1 ping -c 1 -W 1 "$DST" > /dev/null	# resolve ARP first

echo "== functions not traceable (inlined or not instrumented) =="
missing=""
: > $T/set_ftrace_filter
for f in $FUNCS; do
	if grep -qE "^$f( |$)" $T/available_filter_functions; then
		echo "$f" >> $T/set_ftrace_filter
	else
		missing="$missing $f"
	fi
done
echo "${missing# }" | fold -s -w 78

echo "== ftrace: one ping $DST (request out of ns1, reply back) =="
echo function > $T/current_tracer
echo > $T/trace
echo 1 > $T/tracing_on
ip netns exec ns1 ping -c 1 -W 1 "$DST" > /dev/null
echo 0 > $T/tracing_on
# columns: task-pid, CPU, flags (irqs-off, need-resched, hardirq/softirq,
# preempt depth), timestamp, function <- caller
grep -v '^#' $T/trace | sed 's/^ *//' | awk '{ $4 = ""; print }' | head -70
echo nop > $T/current_tracer
: > $T/set_ftrace_filter
echo 1 > $T/tracing_on		# leave the ring buffer usable for others

echo "== bpftrace: kernel stacks (TX in the ping process, RX in softirq) =="
bpftrace -q -e '
kprobe:vnic_xmit /comm == "ping" && @tx == 0/ {
	@tx = 1; printf("TX stack:%s\n", kstack);
}
kprobe:icmp_rcv /@rx == 0/ { @rx = 1; printf("RX stack (comm %s):%s\n", comm, kstack); }
END { clear(@tx); clear(@rx); }' -c "ip netns exec ns1 ping -c 1 -W 1 $DST" |
	sed -E 's/\+[0-9]+$//' | cat -s
