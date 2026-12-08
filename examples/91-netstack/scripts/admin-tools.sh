#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# admin-tools.sh - net-tools commands of the 2007 slides (here the busybox
# versions: Debian 13 no longer installs net-tools by default) next to their
# iproute2 equivalents, then ethtool on a veth and on a netdevsim device.
set -u
. "$(dirname "$0")/lib.sh"
mkns a b
link a a0 192.168.5.1/24 b b0 192.168.5.2/24
ip netns exec a sysctl -qw net.ipv6.conf.a0.accept_dad=0

title "interfaces: ifconfig vs ip addr"
run ip netns exec a busybox ifconfig a0 192.168.5.96 netmask 255.255.255.0
run ip netns exec a busybox ifconfig a0:1 192.168.6.1 netmask 255.255.255.0
run ip netns exec a busybox ifconfig
run ip -n a addr show dev a0
run ip -n a -br addr
echo "(the alias a0:1 is only a label on a second address of a0)"
run ip -n a addr add 2001:db8:10:1::1000/64 dev a0 nodad
run ip -n a -6 addr show dev a0

title "routes: route vs ip route"
run ip netns exec a busybox route add default gw 192.168.5.2
run ip netns exec a busybox route -n
run ip -n a route
run ip -n a route add 2001:db8::/32 via 2001:db8:10:1::ffff
run ip -n a -6 route

title "neighbours: arp vs ip neigh"
run ip netns exec a ping -c1 -q 192.168.5.2
run ip netns exec a busybox arp -n
run ip -n a neigh show

title "sockets: netstat vs ss"
ip netns exec a socat TCP-LISTEN:22,reuseaddr - </dev/null >/dev/null 2>&1 &
sleep 0.3
run ip netns exec a busybox netstat -tln
run ip netns exec a ss -tln
bgkill

title "statistics: netstat -s vs nstat, ip -s link"
run ip -n a -s link show a0
sh_run 'ip netns exec a nstat -az | grep -E "IpInReceives|IpOutRequests|IcmpInEchoReps|TcpActiveOpens"'

title "ethtool on a veth"
run ip netns exec a ethtool -i a0
sh_run 'ip netns exec a ethtool -k a0 | head -20'
run ip netns exec a ethtool -S a0
run ip netns exec a ethtool -l a0

title "ethtool on netdevsim (a simulated multi-queue NIC)"
run modprobe netdevsim
sh_run 'echo "1 1 4" > /sys/bus/netdevsim/new_device'
sleep 0.5
nsim=$(ls /sys/bus/netdevsim/devices/netdevsim1/net/)
echo "netdevsim interface: $nsim"
run ethtool -i $nsim
run ethtool -g $nsim
run ethtool -G $nsim rx 512 tx 512
run ethtool -g $nsim
run ethtool -c $nsim
run ethtool -C $nsim rx-usecs 50
sh_run "ethtool -c $nsim | grep -E '^(rx|tx)-usecs:'"
run ethtool -l $nsim
run ip link set $nsim up
run tc qdisc show dev $nsim
sh_run 'echo 1 > /sys/bus/netdevsim/del_device'
cleanup_ns
