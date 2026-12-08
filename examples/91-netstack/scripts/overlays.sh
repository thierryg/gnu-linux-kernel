#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# overlays.sh - layer-2 and tunnel devices between namespaces: a VLAN-aware
# bridge, a VXLAN overlay, and a WireGuard tunnel configured over genetlink.
set -u
. "$(dirname "$0")/lib.sh"

title "1. a bridge carrying 802.1Q VLANs: h1 and h2 in VLAN 10, h3 in VLAN 20"
# The lab kernel has CONFIG_BRIDGE_VLAN_FILTERING=n: the bridge forwards the
# tagged frames unchanged and the hosts tag them with VLAN sub-interfaces.
sh_run 'zcat /proc/config.gz | grep -E "BRIDGE_VLAN_FILTERING|VLAN_8021Q="'
mkns sw h1 h2 h3
run ip -n sw link add br0 type bridge
for i in 1 2 3; do
	vid=10; [ $i = 3 ] && vid=20
	ip link add p$i netns sw type veth peer name eth0 netns h$i
	ip -n h$i link set eth0 address 02:00:00:00:10:0$i
	ip -n sw link set p$i master br0
	ip -n sw link set p$i up
	ip -n h$i link set eth0 up
	run ip -n h$i link add link eth0 name eth0.$vid type vlan id $vid
	ip -n h$i addr add 10.10.0.$i/24 dev eth0.$vid
	ip -n h$i link set eth0.$vid up
done
run ip -n sw link set br0 up
run ip -n h1 -d link show eth0.10
run ip netns exec h1 ping -c1 -W1 -q 10.10.0.2
run ip netns exec h1 ping -c1 -W1 -q 10.10.0.3
echo "(same subnet, but h3 tags its frames with VLAN 20: h1 never gets an ARP reply)"
run bridge -n sw link show
sh_run 'bridge -n sw fdb show br br0 | grep -v permanent'
run ip netns exec h1 cat /proc/net/vlan/config
cleanup_ns

title "2. VXLAN: an L2 overlay (VNI 42) over a routed underlay, UDP port 4789"
mkns v1 v2
link v1 u1 172.16.0.1/24 v2 u2 172.16.0.2/24
run ip -n v1 link add vx42 type vxlan id 42 remote 172.16.0.2 local 172.16.0.1 dstport 4789 dev u1
run ip -n v2 link add vx42 type vxlan id 42 remote 172.16.0.1 local 172.16.0.2 dstport 4789 dev u2
for n in 1 2; do
	ip -n v$n link set vx42 address 02:00:00:00:42:0$n
	ip -n v$n addr add 192.168.42.$n/24 dev vx42
	ip -n v$n link set vx42 up
done
run ip -n v1 -d link show vx42
run ip netns exec v1 ping -c2 -i0.2 -q 192.168.42.2
run bridge -n v1 fdb show dev vx42
cleanup_ns

title "3. WireGuard (5.6+): keys from openssl, configuration over genetlink"
mkns w1 w2
link w1 e1 172.17.0.1/24 w2 e2 172.17.0.2/24
key() {	# raw X25519 private and public keys, in hex
	openssl genpkey -algorithm X25519 -outform DER -out /tmp/$1.der
	tail -c 32 /tmp/$1.der | od -An -tx1 | tr -d ' \n' > /tmp/$1.priv
	openssl pkey -inform DER -in /tmp/$1.der -pubout -outform DER |
		tail -c 32 | od -An -tx1 | tr -d ' \n' > /tmp/$1.pub
}
key k1
key k2
for n in 1 2; do
	ip -n w$n link add wg0 type wireguard
	ip -n w$n addr add 10.200.0.$n/24 dev wg0
done
sh_run 'ip netns exec w1 wg_setup set wg0 $(cat /tmp/k1.priv) 51820 $(cat /tmp/k2.pub) 172.17.0.2 51820 10.200.0.2/32'
sh_run 'ip netns exec w2 wg_setup set wg0 $(cat /tmp/k2.priv) 51820 $(cat /tmp/k1.pub) 172.17.0.1 51820 10.200.0.1/32'

for n in 1 2; do ip -n w$n link set wg0 up; done
run ip -n w1 -d link show wg0
run ip netns exec w1 ping -c3 -i0.2 10.200.0.2
run ip netns exec w1 wg_setup show wg0
run ip netns exec w1 ss -uan
cleanup_ns
