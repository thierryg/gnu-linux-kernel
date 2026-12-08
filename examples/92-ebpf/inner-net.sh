#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# inner-net.sh - runs in the VM: XDP, tc/tcx, cgroup_skb, socket filters, sockmap,
# BPF TCP congestion control (XI.6).
set -u
E=/work/examples/92-ebpf
. $E/scripts/lib.sh
cd $E/net
mount -t bpf bpf /sys/fs/bpf
x sh ../scripts/netns-veth.sh up
x "ip -br addr; ip -n peer -br addr"

sec "XI.6.1 XDP firewall (native mode on veth, link pinned in bpffs)"
x ./xdpfw/xdpfw attach veth0 drv
x "ip -d link show veth0 | grep -E 'xdp|prog'"
x "ip netns exec peer ping -c 2 -W 1 10.0.0.1 | tail -2"
x ./xdpfw/xdpfw block 10.0.0.2
x "ip netns exec peer ping -c 3 -W 1 10.0.0.1 | tail -2"
x ./xdpfw/xdpfw stats
x ls -l /sys/fs/bpf/xdpfw
x bpftool net show dev veth0
x bpftool link show
x ./xdpfw/xdpfw unblock 10.0.0.2
x "ip netns exec peer ping -c 1 -W 1 10.0.0.1 | tail -2"
x ./xdpfw/xdpfw detach
x "ip link show veth0 | head -1"
x ./xdpfw/xdpfw attach veth0 skb
x "ip link show veth0 | grep -o 'xdpgeneric'; bpftool net show dev veth0 | head -2"
x ./xdpfw/xdpfw detach

sec "XI.6.2 XDP_TX and XDP_REDIRECT (iproute2 loader)"
x "llvm-objdump -h xdpact/xdp_actions.bpf.o | grep -E 'xdp|maps|bss'"
x ip -n peer link set dev veth1 xdpdrv obj xdpact/xdp_actions.bpf.o program xdp_pass
x ip link set dev veth0 xdpdrv obj xdpact/xdp_actions.bpf.o program xdp_pong
x "ip netns exec peer ping -c 3 -W 1 10.0.0.1 | tail -2"
x "bpftool map dump name xdp_acti.bss"
x ip link set dev veth0 xdpdrv off
x ip link set dev veth0 xdpdrv obj xdpact/xdp_actions.bpf.o program xdp_redir
x ip -n sink link set dev veth3 xdpdrv obj xdpact/xdp_actions.bpf.o program xdp_pass
x "bpftool map update name tx_port key 0 0 0 0 value \$(cat /sys/class/net/veth2/ifindex) 0 0 0"
x "bpftool map dump name tx_port"
x "(ip netns exec sink timeout 6 tcpdump -c 3 -n -i veth3 icmp 2>/dev/null &); sleep 1; ip netns exec peer ping -c 3 -W 1 10.0.0.1 | tail -2; sleep 1"
x ip link set dev veth0 xdpdrv off
x ip -n peer link set dev veth1 xdpdrv off

sec "XI.6.3 tc (cls_bpf direct-action) and tcx"
x modprobe sch_ingress
x modprobe cls_bpf
x tc qdisc add dev veth0 clsact
x tc filter add dev veth0 egress bpf da obj tccount/tccount.bpf.o sec tc
x tc filter show dev veth0 egress
x "(sleep 1; ip netns exec peer ping -c 3 -i 0.2 10.0.0.1 >/dev/null) & ./tccount/tccount veth0 3"
x "bpftool map dump name counts | head -12"
x "(./tccount/tccount veth0 2 >/dev/null &); sleep 1; bpftool net show dev veth0"
x tc qdisc del dev veth0 clsact

sec "XI.6.4 cgroup_skb egress accounting + filtering"
x "./cgskb/cgskb /sys/fs/cgroup/netdemo 'ping -c 2 -i 0.2 10.0.0.2 >/dev/null; echo hi | socat - UDP:10.0.0.2:9999; echo udp/9999 rc=\$?; echo hi | socat - UDP:10.0.0.2:9998; echo udp/9998 rc=\$?'"

sec "XI.6.5 socket filters: classic BPF vs eBPF"
x tcpdump -d icmp
x tcpdump -dd icmp
x "(sleep 1; ping -c 3 -i 0.2 127.0.0.1 >/dev/null) & ./sockfilter/sockfilter cbpf lo 3"
x "(sleep 1; ping -c 3 -i 0.2 127.0.0.1 >/dev/null; echo x | socat - UDP:127.0.0.1:9 2>/dev/null) & ./sockfilter/sockfilter ebpf lo 3"
x "(./sockfilter/sockfilter cbpf lo 3 >/dev/null &); (./sockfilter/sockfilter ebpf lo 3 >/dev/null &); sleep 1.5; bpftool prog show | grep -A2 'socket_filter'; ss -0 -p | grep -c sockfilter; sleep 2"

sec "XI.6.6 sockmap / sk_msg redirection"
x "./sockmap/sockmap \"socat TCP-LISTEN:5555,reuseaddr EXEC:cat & sleep 0.5; printf 'hello through sockmap\\\\n' | socat -t1 - TCP:127.0.0.1:5555; wait\""

sec "XI.6.7 TCP congestion control in BPF (struct_ops)"
x cat /proc/sys/net/ipv4/tcp_available_congestion_control
x bpftool struct_ops register tcpca/tcpca.bpf.o /sys/fs/bpf
x cat /proc/sys/net/ipv4/tcp_available_congestion_control
x bpftool struct_ops show
x "iperf3 -s -D -1; sleep 0.5; iperf3 -c 127.0.0.1 -n 20M -C bpf_lab_reno | grep -E 'sender|receiver'"
x "(iperf3 -s -1 >/dev/null &); sleep 0.5; (iperf3 -c 127.0.0.1 -t 2 -C bpf_lab_reno >/dev/null &); sleep 1; ss -tin dst 127.0.0.1:5201 | grep -oE 'bpf_lab_reno|cwnd:[0-9]+' | head -2; sleep 1.5"
x bpftool map dump name tcpca.bss
x "bpftool struct_ops dump name lab_reno | head -20"
x rm /sys/fs/bpf/lab_reno
x cat /proc/sys/net/ipv4/tcp_available_congestion_control
x sh ../scripts/netns-veth.sh down
