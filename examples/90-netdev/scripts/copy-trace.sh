#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# copy-trace.sh - where do the bytes get copied? TCP transfers ns1 -> ns2
#                 (topo.sh up veth) with send(), sendfile() and MSG_ZEROCOPY:
#   - bpftrace counts skb_copy_datagram_iter() (RX: skb -> user buffer, its
#     4th argument is the length) and skb_copy_ubufs() (zero-copy fragments
#     copied anyway because the skb loops back to a local socket);
#   - perf samples the whole VM: share of _copy_from_iter() (TX: user buffer
#     -> skb, from tcp_sendmsg_locked()) and _copy_to_iter() (RX). These two
#     cannot be probed: kprobe and fentry both fail with EINVAL on them.
#
#   copy-trace.sh USERPROG_DIR
set -eu
U=$1

PROG='
kprobe:skb_copy_datagram_iter { @rx_calls = count(); @rx_bytes = sum(arg3); }
kprobe:skb_copy_ubufs         { @ubuf = count(); }
END {
	printf("   rx copy %7d calls %6d MiB | skb_copy_ubufs %d\n",
	       (uint64)@rx_calls, (uint64)@rx_bytes / 1048576, (uint64)@ubuf);
	clear(@rx_calls); clear(@rx_bytes); clear(@ubuf);
}'

measure() {	# measure LABEL COMMAND (no quotes inside COMMAND)
	echo "-- $1"
	perf record -q -a -o /tmp/cp.data -- bpftrace -q -e "$PROG" -c "$2" 2>&1 |
		grep -E 'rx copy|sender|receiver|MiB|ERROR' | grep -v -- '- - -' |
		sed -E 's/^\[ *[0-9]+\] +//'
	perf report -q -i /tmp/cp.data --sort symbol --stdio 2>/dev/null |
		grep -E ' (_copy_from_iter|_copy_to_iter)( |$)' |
		awk '{ printf "   perf: %s of all samples in %s\n", $1, $3 }'
}

ip netns exec ns2 sh -c "$U/zcsend -s -p 7100 & $U/zcsend -s -p 7101 &"
ip netns exec ns2 sh -c 'iperf3 -s -D -p 5302'
sleep 0.5
measure "iperf3 TCP, send()/recv(), 2 s" \
	"ip netns exec ns1 iperf3 -c 10.9.0.2 -p 5302 -t 2"
measure "iperf3 TCP, sendfile() (-Z), 2 s" \
	"ip netns exec ns1 iperf3 -c 10.9.0.2 -p 5302 -t 2 -Z"
measure "zcsend 1 GiB, send()" \
	"ip netns exec ns1 $U/zcsend -c 10.9.0.2 -p 7100 -m 1024"
measure "zcsend 1 GiB, MSG_ZEROCOPY" \
	"ip netns exec ns1 $U/zcsend -c 10.9.0.2 -p 7101 -m 1024 -z"

echo "== perf: top kernel symbols during iperf3 TCP (both ends, all CPUs) =="
perf record -q -a -g -o /tmp/perf.data -- \
	ip netns exec ns1 iperf3 -c 10.9.0.2 -p 5302 -t 2 > /dev/null 2>&1
perf report -q -i /tmp/perf.data --no-children --sort symbol --stdio -g none \
	2>/dev/null | grep -v '^$' | awk '{ print $1, $2, $3 }' | head -20
pkill iperf3 || true
pkill zcsend || true
rm -f /tmp/perf.data /tmp/cp.data
