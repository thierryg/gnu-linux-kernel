#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# nfqueue.sh - user-space verdicts: an nftables rule queues UDP to port 5000
# to queue 0; nfq_verdict decides NF_ACCEPT or NF_DROP for each packet.
set -u
. "$(dirname "$0")/lib.sh"
mkns a b
link a a0 10.8.0.1/24 b b0 10.8.0.2/24

title "the lab kernel has CONFIG_NETFILTER_NETLINK_QUEUE=n"
sh_run 'zcat /proc/config.gz | grep -E "NETLINK_QUEUE|NFT_QUEUE"'
run modprobe nfnetlink_queue
echo "(rebuilt here as out-of-tree modules from /opt/linux, see intree/Makefile)"
run modprobe nf_tables
run insmod $D/intree/nfnetlink_queue.ko
run insmod $D/intree/nft_queue.ko

title "queue rule, receiver, and the user-space verdict program"
run ip netns exec b nft add table inet q
run ip netns exec b nft add chain inet q in '{ type filter hook input priority 0; }'
run ip netns exec b nft add rule inet q in udp dport 5000 counter queue num 0
ip netns exec b socat -u UDP-RECV:5000 OPEN:/tmp/q.txt,creat,trunc 2>/dev/null &
timeout 20 ip netns exec b nfq_verdict 0 6 > /tmp/nfq.txt 2>&1 &
sleep 0.5
for m in "hello 1" "drop this" "hello 2" "drop that"; do
	sh_run "echo '$m' | ip netns exec a socat -u - UDP:10.8.0.2:5000"
	sleep 0.1
done
sleep 0.5
title "the queue as the kernel sees it, while nfq_verdict is bound"
run ip netns exec b cat /proc/net/netfilter/nfnetlink_queue
echo "(queue, portid, waiting, copy mode, copy range, queue dropped, user dropped, last id, 1)"
bgkill
title "the verdicts"
run cat /tmp/nfq.txt
title "what the UDP socket received"
run cat /tmp/q.txt
run ip netns exec b nft list chain inet q in

title "with no listener: 'bypass' accepts, the default drops"
run ip netns exec b nft flush chain inet q in
run ip netns exec b nft add rule inet q in udp dport 5000 queue num 3 bypass
run ip netns exec b nft add rule inet q in udp dport 5001 counter queue num 4
ip netns exec b socat -u UDP-RECV:5000 OPEN:/tmp/q2.txt,creat,trunc 2>/dev/null &
ip netns exec b socat -u UDP-RECV:5001 OPEN:/tmp/q3.txt,creat,trunc 2>/dev/null &
sleep 0.3
sh_run "echo 'bypass' | ip netns exec a socat -u - UDP:10.8.0.2:5000"
sh_run "echo 'no bypass' | ip netns exec a socat -u - UDP:10.8.0.2:5001"
sleep 0.3
run cat /tmp/q2.txt
run cat /tmp/q3.txt
run ip netns exec b nft list chain inet q in
bgkill
cleanup_ns
rmmod nft_queue nfnetlink_queue
