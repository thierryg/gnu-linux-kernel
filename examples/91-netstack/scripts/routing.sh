#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# routing.sh - static routing through two routers, the FIB as the kernel
# shows it, route lookups, policy routing, ECMP with nexthop objects, and
# rtnetlink seen from a C program.
#   h1 10.0.1.1 -- r1 -- 10.0.12.0/24 (two links) -- r2 -- h2 10.0.2.1
set -u
. "$(dirname "$0")/lib.sh"
mkns h1 r1 r2 h2
link h1 h1-r1 10.0.1.1/24 r1 r1-h1 10.0.1.254/24
link r1 r1-a 10.0.12.1/30 r2 r2-a 10.0.12.2/30
link r1 r1-b 10.0.12.5/30 r2 r2-b 10.0.12.6/30
link r2 r2-h2 10.0.2.254/24 h2 h2-r2 10.0.2.1/24
for r in r1 r2; do ip netns exec $r sysctl -qw net.ipv4.ip_forward=1; done

title "static routes (2007: route add default gw ...; today: ip route)"
run ip -n h1 route add default via 10.0.1.254
run ip -n h2 route add default via 10.0.2.254
run ip -n r1 route add 10.0.2.0/24 via 10.0.12.2
run ip -n r2 route add 10.0.1.0/24 via 10.0.12.1
run ip -n r1 route show
run ip netns exec r1 busybox route -n
echo "(busybox route: the net-tools view of the same table, read from /proc/net/route)"
run ip netns exec r1 cat /proc/net/route

title "every hop decrements the TTL"
run ip netns exec h1 ping -c1 10.0.2.1
run ip netns exec h1 busybox traceroute -n -q1 -w1 10.0.2.1

title "the lookup the kernel would do (fib_lookup through rtnetlink)"
run ip -n r1 route get 10.0.2.1
run ip -n r1 route get 10.0.2.1 from 10.0.1.1 iif r1-h1
run ip -n r1 route get 8.8.8.8

title "all tables: local (255), main (254), default (253)"
run ip -n r1 route show table local
run ip -n r1 rule show

title "the LC-trie: /proc/net/fib_trie and fib_triestat"
run ip netns exec r1 cat /proc/net/fib_trie
sh_run 'ip netns exec r1 cat /proc/net/fib_triestat | head -24'

title "policy routing: traffic from 10.0.1.128/25 uses table 100 (link b)"
run ip -n h1 addr add 10.0.1.200/24 dev h1-r1
run ip -n r1 route add 10.0.2.0/24 via 10.0.12.6 table 100
run ip -n r1 rule add from 10.0.1.128/25 lookup 100 priority 1000
run ip -n r1 rule show
run ip -n r1 route get 10.0.2.1 from 10.0.1.1 iif r1-h1
run ip -n r1 route get 10.0.2.1 from 10.0.1.200 iif r1-h1
run ip -n r1 rule del priority 1000

title "ECMP with nexthop objects (5.3+): one route, two paths"
run ip -n r1 nexthop add id 1 via 10.0.12.2 dev r1-a
run ip -n r1 nexthop add id 2 via 10.0.12.6 dev r1-b
run ip -n r1 nexthop add id 10 group 1/2
run ip -n r1 route replace 10.0.2.0/24 nhid 10
run ip -n r1 nexthop show
run ip -n r1 route show 10.0.2.0/24
run ip netns exec r1 sysctl -w net.ipv4.fib_multipath_hash_policy=1
for sport in 1000 1001 1002 1003 1004 1005; do
	run ip -n r1 route get 10.0.2.1 from 10.0.1.1 iif r1-h1 ipproto udp sport $sport dport 53
done
run ip netns exec h1 ping -c1 -q 10.0.2.1

title "rtnetlink from C: dump links and routes, then watch changes"
run ip netns exec r1 nl_dump links
run ip netns exec r1 nl_dump routes
timeout 10 ip netns exec r1 nl_dump monitor 3 > /tmp/mon.txt &
sleep 0.3
run ip -n r1 route add 192.0.2.0/24 via 10.0.12.2
run ip -n r1 link add dummy0 address 02:00:00:00:00:99 type dummy
run ip -n r1 route del 192.0.2.0/24
sleep 0.3
wait
run cat /tmp/mon.txt
cleanup_ns
