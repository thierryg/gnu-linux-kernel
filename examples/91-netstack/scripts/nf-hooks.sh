#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# nf-hooks.sh - load nfstats.ko (per-netns IPv4 hooks), send ICMP, TCP and UDP
# through a 3-namespace topology, read /proc/net/nfstats in each namespace,
# change the dropped port at run time, list the hooks with "nft list hooks".
set -u
. "$(dirname "$0")/lib.sh"
topo3
ip netns exec r sysctl -qw net.ipv4.ip_forward=1

title "load the module: pernet init runs for every existing namespace"
run insmod $D/nf_stats/nfstats.ko
sh_run 'dmesg | grep nfstats'
run ls -l /proc/net/nfstats

title "traffic: 3 pings h1 -> h2 (forwarded by r), UDP to 9999 and 9998"
run ip netns exec h1 ping -c3 -i0.2 -q 10.0.2.1
ip netns exec h2 socat -u UDP-RECV:9998 OPEN:/tmp/udp9998.txt,creat,trunc 2>/dev/null &
sleep 0.3
sh_run 'echo hello | ip netns exec h1 socat -u - UDP:10.0.2.1:9998'
sh_run 'echo blocked | ip netns exec h1 socat -u - UDP:10.0.2.1:9999'
sleep 0.3
bgkill
run cat /tmp/udp9998.txt

title "the same module, three different sets of counters"
for ns in h1 r h2; do
	run ip netns exec $ns cat /proc/net/nfstats
done
sh_run 'dmesg | grep "nfstats: drop"'

title "the parameter is writable (0644): drop 9998 instead"
sh_run 'echo 9998 > /sys/module/nfstats/parameters/drop_port'
sh_run 'echo again | ip netns exec h1 socat -u - UDP:10.0.2.1:9998'
sleep 0.2
sh_run 'ip netns exec h2 cat /proc/net/nfstats | grep -E "hook|LOCAL_IN"'

title "where the hook sits: nft list hooks (all hooks, all users)"
ip netns exec r nft add table ip demo
ip netns exec r nft add chain ip demo in '{ type filter hook input priority 0; }'
run insmod $D/intree/nfnetlink_hook.ko
run ip netns exec r nft list hooks ip

title "unload: pernet exit runs for every namespace"
run rmmod nfstats
sh_run 'dmesg | grep nfstats | tail -1'
sh_run 'ip netns exec h1 cat /proc/net/nfstats'
cleanup_ns
