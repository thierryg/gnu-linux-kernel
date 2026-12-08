#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# iperf3-measure.sh - throughput tests, one summary line per test.
#
#   iperf3-measure.sh lo           TCP and UDP over 127.0.0.1 (root netns)
#   iperf3-measure.sh veth|vnic    TCP/UDP from ns1 to ns2 (topo.sh up ...)
#
# Each test runs DUR seconds (default 3). UDP uses 1400-byte datagrams at
# full speed (-b 0). Columns: Gbit/s received, TCP retransmits or UDP loss,
# CPU time of the sender and of the receiver divided by wall time, in percent
# (100% = one CPU busy), as iperf3 reports them.
set -eu
DUR=${DUR:-3}
MODE=${1:-lo}
if [ "$MODE" = lo ]; then
	CLI="" SRV="" DST=127.0.0.1
else
	CLI="ip netns exec ns1" SRV="ip netns exec ns2" DST=10.9.0.2
	case $MODE in veth) DEV=veth0 ;; *) DEV=vnic0 ;; esac
fi

run() {	# run LABEL iperf3-client-options...
	label=$1; shift
	$SRV iperf3 -s -1 -D -p 5301 >/dev/null 2>&1
	sleep 0.5
	$CLI iperf3 -c $DST -p 5301 -t "$DUR" -J "$@" > /tmp/iperf3.json || true
	python3 - "$label" <<'EOF'
import json, sys
j = json.load(open("/tmp/iperf3.json"))
e = j["end"]
cpu = e.get("cpu_utilization_percent", {})
if "sum_received" in e:                                # TCP
    r = e["sum_received"]
    extra = "retr %d" % e["sum_sent"].get("retransmits", 0)
else:                                                  # UDP
    r = e["sum"]
    extra = "loss %.1f%%" % r.get("lost_percent", 0)
print("%-34s %7.2f Gbit/s  %-11s cpu snd %5.1f%% rcv %5.1f%%" % (
    sys.argv[1], r["bits_per_second"] / 1e9, extra,
    cpu.get("host_total", 0), cpu.get("remote_total", 0)))
EOF
	sleep 0.5
}

run "$MODE TCP"
run "$MODE UDP 1400 B" -u -b 0 -l 1400
run "$MODE TCP sendfile (-Z)" -Z
if [ "$MODE" != lo ]; then
	$CLI ethtool -K $DEV tso off gso off 2>/dev/null
	run "$MODE TCP, TSO+GSO off on $DEV"
	$CLI ethtool -K $DEV tso on gso on 2>/dev/null
fi
rm -f /tmp/iperf3.json
