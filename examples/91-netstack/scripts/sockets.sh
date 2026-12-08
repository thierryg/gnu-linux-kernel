#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# sockets.sh - the BSD socket API in C: sockaddr formats, a TCP echo server
# on epoll with IPv4 and IPv6 clients, ss and /proc/net/tcp, batched UDP,
# SCM_RIGHTS over AF_UNIX, raw and "ping" ICMP sockets, a classic BPF filter.
set -u
. "$(dirname "$0")/lib.sh"
ip link set lo up

title "socket address structures (x86-64)"
run sockaddr_info localhost http

title "TCP: epoll echo server, one IPv4 and one IPv6 client"
timeout 15 tcp_echo_epoll 7000 2 > /tmp/srv.txt &
sleep 0.3
run tcp_client 127.0.0.1 7000 "hello over IPv4"
run tcp_client ::1 7000 "hello over IPv6"
wait
run cat /tmp/srv.txt

title "ss and /proc/net/tcp (inet_diag rebuilt out of tree, see intree/)"
run insmod $D/intree/inet_diag.ko
run insmod $D/intree/tcp_diag.ko
run insmod $D/intree/udp_diag.ko
run insmod $D/intree/unix_diag.ko
timeout 15 tcp_echo_epoll 7001 1 > /dev/null &
sleep 0.3
timeout 15 tcp_client 127.0.0.1 7001 "keep me open" 2 > /dev/null &
sleep 0.5
sh_run 'ss -tanpi | sed "s/[[:space:]]*\$//"'
run ss -s
sh_run 'cat /proc/net/tcp | cut -c1-120'
title "decode /proc/net/tcp (hex addresses, little-endian on x86)"
run sh $D/scripts/proc-net-tcp.sh
wait
run ss -tan state time-wait

title "UDP: sendmmsg/recvmmsg"
timeout 15 udp_mmsg recv 7100 20 > /tmp/udp.txt &
sleep 0.3
run udp_mmsg send 127.0.0.1 7100 20
wait
run cat /tmp/udp.txt

title "AF_UNIX: pass a file descriptor with SCM_RIGHTS"
echo "secret held by the parent" > /tmp/secret.txt
run unix_fdpass /tmp/secret.txt
run ss -xa

title "ICMP: raw socket (CAP_NET_RAW) and ping socket"
run raw_ping raw 127.0.0.1 2
run sysctl net.ipv4.ping_group_range
run raw_ping dgram 127.0.0.1 2
run sysctl -w net.ipv4.ping_group_range='0 0'
run raw_ping dgram 127.0.0.1 2

title "classic BPF socket filter on AF_PACKET (udp dst port 7777)"
sh_run 'tcpdump -d -y EN10MB "udp dst port 7777"'
timeout 15 cbpf_filter lo 2 > /tmp/bpf.txt &
sleep 0.5
for p in 7777 7777 7777 7778 7779; do
	echo x | socat -u - UDP:127.0.0.1:$p
done
ping -c3 -i0.2 -q 127.0.0.1 > /dev/null
wait
run cat /tmp/bpf.txt
run sysctl net.core.bpf_jit_enable
