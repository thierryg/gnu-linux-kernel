#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# iptables-compare.sh - the same rule through iptables-nft (nf_tables in the
# kernel) and iptables-legacy (x_tables, CONFIG_NETFILTER_XTABLES_LEGACY,
# off by default since 6.17), and iptables-translate for the slide's rules.
set -u
. "$(dirname "$0")/lib.sh"
mkns a b
link a a0 10.9.0.1/24 b b0 10.9.0.2/24

title "which iptables is 'iptables'?"
run iptables --version
run readlink -f /usr/sbin/iptables
run update-alternatives --display iptables

title "iptables-nft: the rule lands in nf_tables"
run ip netns exec b iptables-nft -A INPUT -p udp --dport 9 -j DROP
run ip netns exec b iptables-nft -L INPUT -n -v
run ip netns exec b nft list ruleset
sh_run 'lsmod | grep -E "^(nf_tables|nft_compat|x_tables|ip_tables|iptable_filter|xt_tcpudp) "'

title "iptables-legacy: the same rule in x_tables (another namespace)"
run ip netns exec a iptables-legacy -A INPUT -p udp --dport 9 -j DROP
run ip netns exec a iptables-legacy -L INPUT -n -v
run ip netns exec a nft list ruleset
run ip netns exec a cat /proc/net/ip_tables_names
sh_run 'lsmod | grep -E "^(ip_tables|iptable_filter|x_tables|xt_tcpudp) "'
title "both families are now active hooks in netns a"
run insmod $D/intree/nfnetlink_hook.ko
run ip netns exec a nft list hooks ip

title "the slide's commands, translated (iptables-translate)"
for r in "-P INPUT DROP" \
	 "-A INPUT -i eth0 -p tcp --dport 80 -j ACCEPT" \
	 "-A OUTPUT -o eth0 -p tcp --sport 80 -j ACCEPT" \
	 "-A INPUT -m conntrack --ctstate ESTABLISHED,RELATED -j ACCEPT" \
	 "-A INPUT -p icmp --icmp-type echo-request -m limit --limit 5/s -j ACCEPT" \
	 "-A INPUT -p tcp --dport 22 -j LOG --log-prefix ssh:" \
	 "-A INPUT -p tcp --dport 23 -j REJECT --reject-with tcp-reset" \
	 "-t nat -A POSTROUTING -o ppp0 -j MASQUERADE" \
	 "-t nat -A PREROUTING -i eth1 -p tcp --dport 80 -j DNAT --to-destination 192.168.1.10:8080" \
	 "-t nat -A POSTROUTING -s 192.168.1.0/24 -o eth1 -j SNAT --to-source 203.0.113.1" \
	 "-t mangle -A PREROUTING -p tcp --dport 25 -j MARK --set-mark 2" \
	 "-A INPUT -p udp -j NFQUEUE --queue-num 0"; do
	# shellcheck disable=SC2086
	run iptables-translate $r
done
cleanup_ns
