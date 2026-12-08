#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# xdp.sh - load XDP programs on veth interfaces with ip(8), read their maps
# with bpftool: xdp_count counts frames per protocol and drops UDP/7777.
# Part XI covers XDP, tc/tcx and the other BPF networking hooks in depth.
set -u
. "$(dirname "$0")/lib.sh"
mkns a b
link a a0 10.6.0.1/24 b b0 10.6.0.2/24
mountpoint -q /sys/fs/bpf || mount -t bpf bpf /sys/fs/bpf

title "the object file: an ELF with a section 'xdp' and a map"
run llvm-objdump -h $B/xdp_count.bpf.o
title "attach to b0 (native veth XDP) and send traffic from a"
run ip -n b link set dev b0 xdp obj $B/xdp_count.bpf.o sec xdp
run ip -n b link show dev b0
run ip netns exec b bpftool net show
run ip netns exec a ping -c3 -i0.2 -q 10.6.0.2
ip netns exec b socat -u UDP-RECV:7000 OPEN:/tmp/u7000.txt,creat,trunc 2>/dev/null &
sleep 0.3
for p in 7777 7777 7777 7000; do
	sh_run "echo to-$p | ip netns exec a socat -u - UDP:10.6.0.2:$p"
done
sleep 0.3
bgkill
run cat /tmp/u7000.txt
title "the per-CPU counters (keys: 0 icmp, 1 tcp, 2 udp, 3 other, 4 dropped)"
run ip netns exec b bpftool map dump name xdp_stats
run ip netns exec b ethtool -S b0
run ip netns exec b bpftool prog show name xdp_count
run ip -n b link set dev b0 xdp off

title "generic (skb) mode on loopback, for any device"
run ip link set dev lo xdpgeneric obj $B/xdp_count.bpf.o sec xdp
run ip link show dev lo
run ip link set dev lo xdpgeneric off
cleanup_ns
