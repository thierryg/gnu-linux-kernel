#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# ipv6-demo.sh - dual stack between namespaces: link-local addresses, SLAAC
# from a Router Advertisement (ra_send.py), privacy (temporary) addresses,
# NDP neighbours, a routed IPv6 path, and a dual-stack TCP server.
#   h1 -- r (fd00:1::/64 | fd00:2::/64, RAs on both) -- h2
set -u
. "$(dirname "$0")/lib.sh"
mkns h1 r h2
# DAD makes new addresses "tentative" for about a second: skip it in a lab
for ns in h1 r h2; do
	ip netns exec $ns sysctl -qw net.ipv6.conf.default.accept_dad=0
	ip netns exec $ns sysctl -qw net.ipv6.conf.all.accept_dad=0
done
ip netns exec h1 sysctl -qw net.ipv6.conf.default.use_tempaddr=2
link h1 h1-r 10.0.1.1/24 r r-h1 10.0.1.254/24
link r r-h2 10.0.2.254/24 h2 h2-r 10.0.2.1/24
ip -n h1 route add default via 10.0.1.254
ip -n h2 route add default via 10.0.2.254
ip netns exec r sysctl -qw net.ipv4.ip_forward=1
ip netns exec r sysctl -qw net.ipv6.conf.all.forwarding=1

title "is IPv6 there? (the 2007 test, then today's)"
run test -f /proc/net/if_inet6
sh_run 'test -f /proc/net/if_inet6 && echo "IPv6 support available"'
sh_run 'zcat /proc/config.gz | grep "^CONFIG_IPV6="'
run ip netns exec h1 cat /proc/net/if_inet6

title "every interface gets a link-local fe80::/64 address"
run ip -n h1 -6 addr show dev h1-r
run ip -n r -6 addr add fd00:1::1/64 dev r-h1
run ip -n r -6 addr add fd00:2::1/64 dev r-h2
llr=$(ip -n r -6 addr show dev r-h1 scope link | awk '/inet6/ {print $2}' | cut -d/ -f1)
run ip netns exec h1 ping -6 -c1 -q $llr%h1-r

title "SLAAC: the router advertises fd00:1::/64 and fd00:2::/64"
run ip netns exec r python3 $B/ra_send.py r-h1 fd00:1::/64 2
run ip netns exec r python3 $B/ra_send.py r-h2 fd00:2::/64 2
sleep 0.5
run ip -n h1 -6 addr show dev h1-r
run ip -n h1 -6 route
run ip -n h2 -6 -br addr
echo "(h1: use_tempaddr=2 adds a random temporary address, RFC 8981; h2: EUI-64 only)"

title "dual-stack ping through the router"
h2g=$(ip -n h2 -6 addr show dev h2-r scope global | awk '/inet6/ {print $2}' | cut -d/ -f1 | head -1)
run ip netns exec h1 ping -c1 -q 10.0.2.1
run ip netns exec h1 ping -6 -c1 $h2g
run ip netns exec h1 busybox traceroute6 -n -q1 -w1 $h2g

title "NDP replaces ARP: neighbour cache after the pings"
run ip -n h1 -6 neigh show
run ip -n r neigh show

title "one AF_INET6 socket serves both families"
timeout 15 ip netns exec h2 tcp_echo_epoll 7000 2 > /tmp/srv6.txt &
sleep 0.3
run ip netns exec h1 tcp_client 10.0.2.1 7000 "via IPv4"
run ip netns exec h1 tcp_client $h2g 7000 "via IPv6"
wait
run cat /tmp/srv6.txt

title "per-interface IPv6 knobs"
sh_run 'ip netns exec h1 sysctl -a 2>/dev/null | grep "net.ipv6.conf.h1-r\." | grep -E "accept_ra |autoconf|use_tempaddr|addr_gen_mode|forwarding|disable_ipv6|hop_limit|mtu |temp_prefered_lft|temp_valid_lft"'
run ip netns exec h1 sysctl -w net.ipv6.conf.h1-r.disable_ipv6=1
run ip -n h1 -6 addr show dev h1-r
cleanup_ns
