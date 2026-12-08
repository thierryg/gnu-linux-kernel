# SPDX-License-Identifier: BSD-3-Clause
# t10-pitfalls.sh - each classic trap, reproduced.

topo2
P=$B/c/pitfalls

title "partial writes"
run "$P" partial

title "SIGPIPE: writing to a closed connection, five languages"
bg closer srv "$P" closer 7700 7
nrun cli "$P" sigpipe 10.0.0.1 7700
nrun cli "$P" sigpipe 10.0.0.1 7700 nosignal
nrun cli "$B/cpp/sigpipe" 10.0.0.1 7700
nrun cli "$B/go/sigpipe" 10.0.0.1 7700
nrun cli "$B/rust/sigpipe" 10.0.0.1 7700
nrun cli $PY "$D/10-pitfalls/python/sigpipe.py" 10.0.0.1 7700
nrun cli "$B/cpp/sigpipe" 10.0.0.1 7700 nosignal
logof closer

title "EINTR: SIGALRM after 1 s, data after 2 s"
for m in norestart restart timeout; do
	run "$P" eintr $m
done

title "TIME_WAIT and SO_REUSEADDR"
run "$P" timewait 7710
run ss -tan state time-wait

title "Nagle + delayed ACK: write(10 bytes), write(10 bytes), read(1 byte)"
bg nagle srv "$P" nagle-server 7720
for m in nagle nodelay writev; do
	nrun cli "$P" nagle 10.0.0.1 7720 $m
done
stop nagle

title "listen backlog and net.core.somaxconn"
run sysctl net.core.somaxconn net.ipv4.tcp_max_syn_backlog net.ipv4.tcp_abort_on_overflow
run "$P" backlog 7730 2
run nstat -az TcpExtListenOverflows TcpExtListenDrops

title "file descriptor limits"
run sh -c 'ulimit -n; cat /proc/sys/fs/nr_open /proc/sys/fs/file-max'
run "$P" fdlimit

title "byte order"
run "$P" byteorder

title "IPv4-mapped IPv6 and IPV6_V6ONLY"
run sysctl net.ipv6.bindv6only
run "$P" v6only 7740
