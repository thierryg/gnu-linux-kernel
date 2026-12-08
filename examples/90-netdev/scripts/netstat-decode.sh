#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# netstat-decode.sh - decode /proc/net/dev and /proc/net/softnet_stat.
#
#   netstat-decode.sh                 absolute counters
#   netstat-decode.sh -d CMD...       run CMD, print the deltas it caused
#
# softnet_stat has one line per online CPU, in hex. Columns (7.3,
# net/core/net-procfs.c): processed, dropped (backlog full), time_squeeze
# (net_rx_action ran out of budget or time), 6 zero columns kept for ABI,
# received_rps (IPIs received for RPS), flow_limit_count, backlog length,
# CPU index, input_pkt_queue length, process_queue length.
set -eu

snap() {	# snap FILE: one "key value" line per counter
	awk 'NR > 2 { sub(":", " "); print $1 ".rx_bytes", $2; print $1 ".rx_packets", $3;
		print $1 ".rx_drop", $5; print $1 ".tx_bytes", $10;
		print $1 ".tx_packets", $11; print $1 ".tx_drop", $13 }' /proc/net/dev > "$1"
	while read -r p d sq z1 z2 z3 z4 z5 z6 rps fl bl cpu rest; do
		c=$((0x$cpu))
		echo "cpu$c.processed $((0x$p))"
		echo "cpu$c.dropped $((0x$d))"
		echo "cpu$c.time_squeeze $((0x$sq))"
		echo "cpu$c.received_rps $((0x$rps))"
		echo "cpu$c.flow_limit $((0x$fl))"
		echo "cpu$c.backlog $((0x$bl))"
	done < /proc/net/softnet_stat >> "$1"
}

if [ "${1:-}" = "-d" ]; then
	shift
	a=$(mktemp) b=$(mktemp)
	snap "$a"
	"$@" > /dev/null 2>&1 || true
	snap "$b"
	sort -o "$a" "$a"
	sort -o "$b" "$b"
	echo "counter                          delta"
	join "$a" "$b" | awk '$3 - $2 != 0 { printf "%-30s %10d\n", $1, $3 - $2 }'
	rm -f "$a" "$b"
	exit 0
fi

echo "== /proc/net/dev =="
awk 'NR > 2 { sub(":", " ");
	printf "%-10s rx %12s B %9s pkts %6s drop | tx %12s B %9s pkts %6s drop\n",
	       $1, $2, $3, $5, $10, $11, $13 }' /proc/net/dev
echo "== /proc/net/softnet_stat =="
printf "%-4s %10s %8s %12s %12s %10s %8s\n" cpu processed dropped time_squeeze \
       received_rps flow_limit backlog
while read -r p d sq z1 z2 z3 z4 z5 z6 rps fl bl cpu rest; do
	printf "%-4d %10d %8d %12d %12d %10d %8d\n" $((0x$cpu)) $((0x$p)) $((0x$d)) \
	       $((0x$sq)) $((0x$rps)) $((0x$fl)) $((0x$bl))
done < /proc/net/softnet_stat
