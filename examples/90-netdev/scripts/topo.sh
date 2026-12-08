#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# topo.sh - build or remove a two-endpoint test topology.
#
#   topo.sh up veth       ns1/veth0 10.9.0.1  <->  ns2/veth1 10.9.0.2
#   topo.sh up vnic       ns1/vnic0 10.9.0.1  <->  ns2/vnic1 10.9.0.2
#   topo.sh up vnic-root  (root)/vnic0 10.9.0.1  <->  ns2/vnic1 10.9.0.2
#   topo.sh down          delete ns1 and ns2 (moved devices return to root)
#
# vnic needs vnic.ko loaded. Prints the resulting addresses.
set -eu

ns_exec() {	# ns_exec NS|root CMD...
	ns=$1; shift
	if [ "$ns" = root ]; then "$@"; else ip netns exec "$ns" "$@"; fi
}

endpoint() {	# endpoint NS DEV ADDR
	if [ "$1" != root ]; then
		ip netns list | grep -qw "$1" || ip netns add "$1"
		ip link set "$2" netns "$1"
		ip -n "$1" link set lo up
	fi
	ns_exec "$1" ip addr add "$3/24" dev "$2"
	ns_exec "$1" ip link set "$2" up
}

case "${1:-}-${2:-}" in
up-veth)
	ip netns add ns1
	ip netns add ns2
	ip -n ns1 link add veth0 type veth peer name veth1 netns ns2
	ip -n ns1 addr add 10.9.0.1/24 dev veth0
	ip -n ns2 addr add 10.9.0.2/24 dev veth1
	for n in ns1 ns2; do ip -n $n link set lo up; done
	ip -n ns1 link set veth0 up
	ip -n ns2 link set veth1 up
	A=ns1 B=ns2 DA=veth0 DB=veth1 ;;
up-vnic)
	endpoint ns1 vnic0 10.9.0.1
	endpoint ns2 vnic1 10.9.0.2
	A=ns1 B=ns2 DA=vnic0 DB=vnic1 ;;
up-vnic-root)
	endpoint root vnic0 10.9.0.1
	endpoint ns2 vnic1 10.9.0.2
	A=root B=ns2 DA=vnic0 DB=vnic1 ;;
down-*)
	for n in ns1 ns2; do ip netns del $n 2>/dev/null || true; done
	ip addr flush dev vnic0 2>/dev/null || true
	ip link set vnic0 down 2>/dev/null || true
	# a device moved to a namespace comes back to init_net when the
	# namespace dies (veth is destroyed instead); wait for the cleanup
	sleep 1
	exit 0 ;;
*)
	echo "usage: $0 up veth|vnic|vnic-root | down" >&2
	exit 2 ;;
esac
# wait for the carrier (link watch runs asynchronously)
for i in 1 2 3 4 5 6 7 8 9 10; do
	ns_exec "$A" cat /sys/class/net/"$DA"/operstate | grep -q up && break
	sleep 0.2
done
echo "topology $2: $A/$DA $(ns_exec "$A" ip -br addr show "$DA" | awk '{print $2, $3}')" \
     "<-> $B/$DB $(ns_exec "$B" ip -br addr show "$DB" | awk '{print $2, $3}')"
