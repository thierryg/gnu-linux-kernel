#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# netem.sh - queueing disciplines: the default qdisc, then netem to add
# delay, jitter and loss between two namespaces, measured with ping, and a
# rate limit measured with iperf3.
set -u
. "$(dirname "$0")/lib.sh"
mkns a b
link a a0 10.7.0.1/24 b b0 10.7.0.2/24

title "default qdiscs"
run sysctl net.core.default_qdisc
run ip -n a link show a0
echo "(a veth has no queue of its own: noqueue, unless one is added)"
run tc -n a qdisc show dev a0

title "baseline"
run ip netns exec a ping -c5 -i0.2 -q 10.7.0.2

title "netem: 50 ms +- 5 ms on a0's egress"
run tc -n a qdisc add dev a0 root netem delay 50ms 5ms
run tc -n a qdisc show dev a0
run ip netns exec a ping -c5 -i0.2 -q 10.7.0.2

title "netem: 20% loss as well"
run tc -n a qdisc change dev a0 root netem delay 50ms 5ms loss 20%
run ip netns exec a ping -c50 -i0.05 -q 10.7.0.2
run tc -n a -s qdisc show dev a0

title "netem rate: 20 Mbit/s, measured with iperf3"
run tc -n a qdisc replace dev a0 root netem rate 20mbit
ip netns exec b iperf3 -s -1 -D >/dev/null 2>&1
sleep 0.5
sh_run 'ip netns exec a iperf3 -c 10.7.0.2 -t 3 -f m | grep -E "sender|receiver"'

title "fq_codel, the usual distribution default"
run tc -n a qdisc replace dev a0 root fq_codel
run tc -n a -s qdisc show dev a0
run tc -n a qdisc del dev a0 root
cleanup_ns
