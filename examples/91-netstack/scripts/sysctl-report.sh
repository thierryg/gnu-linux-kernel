#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# sysctl-report.sh - the network tunables that matter, with their values in
# the initial namespace and in a fresh one (many net.* knobs are per netns).
set -u
. "$(dirname "$0")/lib.sh"
ip netns add fresh

keys="net.core.default_qdisc net.core.somaxconn net.core.netdev_max_backlog
net.core.netdev_budget net.core.netdev_budget_usecs net.core.rmem_default
net.core.rmem_max net.core.wmem_default net.core.wmem_max net.core.optmem_max
net.core.busy_read net.core.busy_poll net.core.bpf_jit_enable
net.ipv4.ip_forward net.ipv4.conf.all.rp_filter net.ipv4.conf.default.rp_filter
net.ipv4.conf.all.accept_redirects net.ipv4.conf.all.send_redirects
net.ipv4.ip_local_port_range net.ipv4.ip_default_ttl net.ipv4.ip_no_pmtu_disc
net.ipv4.tcp_congestion_control net.ipv4.tcp_available_congestion_control
net.ipv4.tcp_rmem net.ipv4.tcp_wmem net.ipv4.tcp_mem net.ipv4.tcp_syncookies
net.ipv4.tcp_max_syn_backlog net.ipv4.tcp_fin_timeout net.ipv4.tcp_tw_reuse
net.ipv4.tcp_timestamps net.ipv4.tcp_sack net.ipv4.tcp_window_scaling
net.ipv4.tcp_ecn net.ipv4.tcp_fastopen net.ipv4.tcp_mtu_probing
net.ipv4.tcp_notsent_lowat net.ipv4.tcp_slow_start_after_idle
net.ipv4.tcp_keepalive_time net.ipv4.udp_mem net.ipv4.ping_group_range
net.ipv4.icmp_echo_ignore_broadcasts net.ipv4.icmp_ratelimit
net.ipv4.neigh.default.gc_thresh3 net.ipv4.fib_multipath_hash_policy
net.ipv6.conf.all.forwarding net.ipv6.conf.default.accept_ra
net.ipv6.conf.default.use_tempaddr net.ipv6.conf.default.addr_gen_mode
net.ipv6.conf.all.disable_ipv6 net.netfilter.nf_conntrack_max"

title "values: initial namespace | fresh namespace"
modprobe nf_conntrack 2>/dev/null
printf '%-42s %-24s %s\n' key "init_net" "new netns"
for k in $keys; do
	v1=$(sysctl -n "$k" 2>/dev/null | tr '\t' ' ' || echo -)
	v2=$(ip netns exec fresh sysctl -n "$k" 2>/dev/null | tr '\t' ' ' || echo -)
	printf '%-42s %-24s %s\n' "$k" "${v1:--}" "${v2:--}"
done

title "change one: congestion control bbr (module tcp_bbr)"
run sysctl -w net.ipv4.tcp_congestion_control=bbr
run sysctl net.ipv4.tcp_available_congestion_control
sh_run 'lsmod | grep tcp_bbr'
run sysctl -w net.ipv4.tcp_congestion_control=cubic

title "the /proc/sys/net tree of 2007, today"
run ls /proc/sys/net
sh_run 'ls /proc/sys/net/ipv4 | wc -l'
sh_run 'ls /proc/sys/net/ipv4 | grep -E "^tcp_" | wc -l'
run ls /proc/sys/net/ipv4/route
sh_run 'ls /proc/sys/net/ipv4/conf/all | column -c 100'
run ls /proc/sys/net/core
title "two knobs of the 2007 listing: tcp_abc (removed) and tcp_low_latency (kept, no-op)"
run ls /proc/sys/net/ipv4/tcp_abc /proc/sys/net/ipv4/tcp_low_latency
title "/proc/net (per namespace: a link to /proc/self/net)"
run ls -l /proc/net
sh_run 'ls /proc/net | column -c 100'
title "/proc/net/dev and /proc/net/snmp, the raw counters"
run cat /proc/net/dev
sh_run 'grep -E "^(Ip|Tcp):" /proc/net/snmp'
ip netns del fresh
