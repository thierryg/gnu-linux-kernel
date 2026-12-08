#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# nft-router.sh - a complete nftables firewall + NAT on a 3-namespace router:
#   lan (192.168.10.2) -- fw (192.168.10.1 | 203.0.113.1) -- wan (203.0.113.2)
# stateful filtering, a named set, masquerading (SNAT) of the LAN, a port
# forward (DNAT) wan:8080 -> lan:80, a per-source rate-limit meter, counters.
set -u
. "$(dirname "$0")/lib.sh"
mkns lan fw wan
link lan lan0 192.168.10.2/24 fw fw-lan 192.168.10.1/24
link fw fw-wan 203.0.113.1/24 wan wan0 203.0.113.2/24
ip -n lan route add default via 192.168.10.1
# the WAN host has no route to 192.168.10.0/24: only NAT makes it work
ip netns exec fw sysctl -qw net.ipv4.ip_forward=1

title "the ruleset"
run cat $D/scripts/fw.nft
run ip netns exec fw nft -f $D/scripts/fw.nft

title "LAN -> WAN: masqueraded (the WAN server sees 203.0.113.1)"
ip netns exec wan socat TCP-LISTEN:7000,reuseaddr,fork \
	SYSTEM:'echo "wan server: peer is $SOCAT_PEERADDR"' 2>/dev/null &
ip netns exec lan socat TCP-LISTEN:80,reuseaddr,fork \
	SYSTEM:'echo "lan web server: peer is $SOCAT_PEERADDR"' 2>/dev/null &
sleep 0.5
run ip netns exec lan ping -c2 -i0.2 -q 203.0.113.2
run ip netns exec lan socat -T2 - TCP:203.0.113.2:7000

title "WAN -> fw:8080: DNAT to lan:80"
run ip netns exec wan socat -T2 - TCP:203.0.113.1:8080
title "WAN -> fw:22 (not in @allowed_tcp from the WAN side): dropped"
run ip netns exec wan socat -T1 - TCP:203.0.113.1:22,connect-timeout=1
title "WAN -> LAN directly: no route on wan, and forward policy drop on fw"
run ip netns exec wan ping -c1 -W1 -q 192.168.10.2

title "rate-limit meter: 30 fast pings from the LAN to the firewall"
run ip netns exec lan ping -c30 -i0.01 -q 192.168.10.1

title "counters after the tests"
run ip netns exec fw nft list ruleset
run ip netns exec fw nft list set inet fw icmp_flood
title "the rules as JSON (nft -j), first characters"
sh_run 'ip netns exec fw nft -j list chain ip nat postrouting | cut -c1-300'
bgkill
cleanup_ns
