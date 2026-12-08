# SPDX-License-Identifier: BSD-3-Clause
# t09-perf.sh - the same load against every echo server.
# Same VM, same topology (veth between two namespaces), same settings:
# the server is pinned to the last CPU (taskset), the load generator to the
# others; 16 connections, 64-byte messages, 5 s per run, three runs each.
# The VM's steal time (CPU time the host gave to someone else) is printed:
# when it is high, the numbers measure the host's load, not the servers.

topo2
NCPU=$(nproc)
SRVCPU=$((NCPU - 1))
GENCPUS=0-$((NCPU - 2))
[ "$NCPU" -lt 2 ] && GENCPUS=0
CONNS=${CONNS:-16}
SECS=${SECS:-5}
SIZE=${SIZE:-64}

title "setup"
run nproc
run uname -r
echo "server on CPU $SRVCPU, loadgen on CPUs $GENCPUS, $CONNS connections, $SIZE bytes"

SERVERS="c-epoll-et|$B/c/epoll_echo -e 7900
c-epoll-lt|$B/c/epoll_echo 7900
c-io_uring|$B/c/uring_echo 7900
cpp-asio|$B/cpp/asio_echo 7900
go|$B/go/echo_server 7900
rust-threads|$B/rust/thread_echo 7900
rust-epoll|$B/rust/epoll_echo 7900
rust-tokio|$B/rust/tokio_echo 7900
py-selectors|$PY $D/02-concurrent/python/selectors_echo.py 7900
py-asyncio|$PY $D/02-concurrent/python/asyncio_echo.py 7900"

steal() {	# total steal ticks of all CPUs (8th value of the "cpu" line)
	awk '/^cpu / {print $9}' /proc/stat
}
total() {	# total ticks of all CPUs
	awk '/^cpu / {t = 0; for (i = 2; i <= NF; i++) t += $i; print t}' /proc/stat
}
S0=$(steal) T0=$(total)

title "results"
printf '%-13s %-3s %s\n' server run "loadgen output"
echo "$SERVERS" | while IFS='|' read -r name cmd; do
	for r in 1 2 3; do
		# shellcheck disable=SC2086
		ip netns exec srv taskset -c $SRVCPU $cmd > "$LOGS/perf-$name" 2>&1 &
		pid=$!
		waitport srv 7900
		printf '%-13s %-3s ' "$name" "$r"
		ip netns exec cli taskset -c "$GENCPUS" "$B/loadgen" 10.0.0.1 7900 \
			"$CONNS" "$SECS" "$SIZE"
		threads=$(awk '/^Threads/ {print $2}' /proc/$pid/status 2>/dev/null)
		rss=$(awk '/^VmRSS/ {print $2 $3}' /proc/$pid/status 2>/dev/null)
		[ $r = 3 ] && printf '%-17s threads=%s rss=%s\n' "" "$threads" "$rss"
		kill $pid
		wait $pid 2>/dev/null
		sleep 0.5
	done
done
S1=$(steal) T1=$(total)
title "steal time during the measurements"
echo "steal: $((S1 - S0)) of $((T1 - T0)) ticks ($(((S1 - S0) * 100 / (T1 - T0)))%)"
