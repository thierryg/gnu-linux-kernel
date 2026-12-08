#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# nf-xconnect.sh - the 2007 "tunnel in/out" hook, modernized: with
# ip_forward=0 on r, h1 cannot reach h2; nf_xconnect.ko, loaded in r's
# namespace, steals the packets at PRE_ROUTING and transmits them itself.
set -u
. "$(dirname "$0")/lib.sh"
topo3
mac1=$(ip -n h1 -br link show h1-r | awk '{print $3}')
mac2=$(ip -n h2 -br link show h2-r | awk '{print $3}')

title "r does not route: ip_forward is 0 in a new namespace"
run ip netns exec r sysctl net.ipv4.ip_forward
run ip netns exec h1 ping -c2 -W1 -q 10.0.2.1

title "load the hook inside r"
run ip netns exec r insmod $D/nf_xconnect/nf_xconnect.ko dev_a=r-h1 dev_b=r-h2 \
	ip_a=10.0.1.1 ip_b=10.0.2.1 mac_a=$mac1 mac_b=$mac2
run ip netns exec h1 ping -c3 -i0.2 10.0.2.1
echo "(TTL 64: the hook does not decrement it, routing would)"

title "compare with real routing"
run rmmod nf_xconnect
sh_run 'dmesg | grep nf_xconnect'
run ip netns exec r sysctl -w net.ipv4.ip_forward=1
run ip netns exec h1 ping -c1 10.0.2.1
cleanup_ns
