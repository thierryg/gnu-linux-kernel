# SPDX-License-Identifier: BSD-3-Clause
# t05-sockopt.sh - socket options, TCP_INFO, congestion control, SO_REUSEPORT.
# The path srv <-> cli gets 10 ms of delay each way and 1% loss (netem) so
# that RTT, cwnd and retransmissions have something to show.

topo2
modprobe sch_netem 2>/dev/null || true
modprobe tcp_bbr 2>/dev/null || true
ip netns exec cli tc qdisc add dev veth1 root netem delay 10ms loss 1%
ip netns exec srv tc qdisc add dev veth0 root netem delay 10ms

title "the knobs behind the options"
nrun cli sysctl net.core.rmem_max net.core.wmem_max net.ipv4.tcp_rmem net.ipv4.tcp_wmem
nrun cli sysctl net.ipv4.tcp_congestion_control \
	net.ipv4.tcp_available_congestion_control net.ipv4.tcp_allowed_congestion_control
nrun cli tc qdisc show dev veth1

title "TCP_INFO after sending 4 MB, in five languages (default congestion control)"
ip netns exec srv socat -u TCP-LISTEN:7500,fork,reuseaddr /dev/null &
SINK=$!
waitport srv 7500
nrun cli "$B/c/tcpinfo" 10.0.0.1 7500 4000000
nrun cli "$B/cpp/tcpinfo" 10.0.0.1 7500 4000000
nrun cli "$B/go/tcpinfo" 10.0.0.1 7500 4000000
nrun cli "$B/rust/tcpinfo" 10.0.0.1 7500 4000000
nrun cli $PY "$D/05-sockopt/python/tcpinfo.py" 10.0.0.1 7500 4000000

title "TCP_CONGESTION: reno, cubic, bbr on the same lossy path (C, 8 MB)"
for cc in reno cubic bbr; do
	nrun cli "$B/c/tcpinfo" 10.0.0.1 7500 8000000 $cc
done
nrun cli "$B/go/tcpinfo" 10.0.0.1 7500 8000000 bbr
nrun cli $PY "$D/05-sockopt/python/tcpinfo.py" 10.0.0.1 7500 8000000 nosuchcc
kill $SINK

title "SO_REUSEPORT: 4 workers, 4000 connections"
run "$B/c/reuseport" shared 7600 4 4000
run "$B/c/reuseport" reuseport 7601 4 4000
run "$B/c/reuseport" noreuse 7602 4 400
run "$B/go/reuseport" 7603 4 4000
run $PY "$D/05-sockopt/python/reuseport.py" 7604 4 4000
