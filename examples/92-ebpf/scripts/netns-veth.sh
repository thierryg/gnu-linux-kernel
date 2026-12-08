#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# netns-veth.sh up|down - test topology for the XDP/tc examples:
#
#   root namespace                       namespace "peer"
#   veth0 10.0.0.1/24  <--- veth --->    veth1 10.0.0.2/24
#   veth2 10.0.1.1/24  <--- veth --->    veth3 10.0.1.2/24  (namespace "sink")
set -eu
case "${1:-up}" in
up)
	modprobe veth 2>/dev/null || true
	ip netns add peer
	ip netns add sink
	ip link add veth0 type veth peer name veth1 netns peer
	ip link add veth2 type veth peer name veth3 netns sink
	ip addr add 10.0.0.1/24 dev veth0
	ip addr add 10.0.1.1/24 dev veth2
	ip link set veth0 up
	ip link set veth2 up
	ip -n peer addr add 10.0.0.2/24 dev veth1
	ip -n peer link set veth1 up
	ip -n peer link set lo up
	ip -n sink addr add 10.0.1.2/24 dev veth3
	ip -n sink link set veth3 up
	ip -n peer route add default via 10.0.0.1
	ip -n sink route add default via 10.0.1.1
	;;
down)
	ip link del veth0 2>/dev/null || true
	ip link del veth2 2>/dev/null || true
	ip netns del peer 2>/dev/null || true
	ip netns del sink 2>/dev/null || true
	;;
esac
