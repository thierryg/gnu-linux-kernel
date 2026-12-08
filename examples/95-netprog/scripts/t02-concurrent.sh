# SPDX-License-Identifier: BSD-3-Clause
# t02-concurrent.sh - event loops and runtimes, seen from the kernel.
#  1. epoll level-triggered vs edge-triggered: count the wake-ups
#  2. every concurrent server answers 4 parallel connections (sanity check)
#  3. strace of each server serving one client: which system calls the
#     runtime really makes (socket setup, epoll, threads, read/write)

topo2
MSG=$(head -c 1000 /dev/zero | tr '\0' x)

title "1. epoll: level-triggered vs edge-triggered, 16-byte reads, a 1000-byte message"
for mode in lt et; do
	flag=
	[ $mode = et ] && flag=-e
	bg ep$mode srv "$B/c/epoll_echo" $flag -b 16 7100
	ip netns exec cli "$B/c/tcp_echo" client 10.0.0.1 7100 "$MSG" |
		sed 's/x\{20,\}/x.../'
	stop ep$mode INT
done

title "2. the concurrent servers, 4 connections x 1 s each"
SERVERS="c-epoll-et:$B/c/epoll_echo -e 7200
c-io_uring:$B/c/uring_echo 7201
cpp-asio:$B/cpp/asio_echo 7202
go:$B/go/echo_server 7203
rust-threads:$B/rust/thread_echo 7204
rust-epoll:$B/rust/epoll_echo 7205
rust-tokio:$B/rust/tokio_echo 7206 2
py-selectors:$PY $D/02-concurrent/python/selectors_echo.py 7207
py-asyncio:$PY $D/02-concurrent/python/asyncio_echo.py 7208"
echo "$SERVERS" | while IFS=: read -r name cmd; do
	port=${cmd##* }
	case $name in rust-tokio) port=7206 ;; esac
	# shellcheck disable=SC2086
	ip netns exec srv $cmd > "$LOGS/$name" 2>&1 &
	pid=$!
	waitport srv "$port"
	printf '%-13s ' "$name"
	ip netns exec cli "$B/loadgen" 10.0.0.1 "$port" 4 1 64
	kill "$pid"
	wait "$pid" 2>/dev/null
done

title "3. strace -f: one client, seen from each runtime"
# only the calls that matter here; the log starts at listen()
TRACE=listen,accept,accept4,epoll_create1,epoll_ctl,epoll_wait,epoll_pwait,epoll_pwait2
TRACE=$TRACE,read,write,recvfrom,sendto,writev,clone,clone3,io_uring_enter,shutdown,close
strace_one() {	# NAME PORT KILLPATTERN COMMAND...
	name=$1 port=$2 pat=$3
	shift 3
	printf '\n#### %s\n' "$name"
	printf '[srv] $ strace -f -e trace=%s ...' "$TRACE"
	show "$@"
	ip netns exec srv strace -f -qq -e trace=$TRACE -o "$LOGS/st-$name" "$@" \
		> /dev/null 2>&1 &
	waitport srv "$port"
	ip netns exec cli "$B/c/tcp_echo" client 10.0.0.1 "$port" "hello $name" \
		> /dev/null
	sleep 0.3
	pkill -TERM -f "^$pat"
	sleep 0.5
	# drop the runtime's startup reads (files, /proc, /sys) before listen()
	# and Go's preemption signals (SIGURG), counted instead of shown
	sed -n '/listen(/,$p' "$LOGS/st-$name" | grep -v -e 'close(-1' -e '+++ exited' \
		-e SIGURG | head -n "${STRACE_LINES:-28}"
	n=$(grep -c 'SIGURG' "$LOGS/st-$name")
	[ "$n" -eq 0 ] || echo "($n SIGURG lines removed)"
}
strace_one c-epoll 7300 "$B/c/epoll_echo" "$B/c/epoll_echo" -e 7300
strace_one c-io_uring 7301 "$B/c/uring_echo" "$B/c/uring_echo" 7301
strace_one cpp-asio 7302 "$B/cpp/asio_echo" "$B/cpp/asio_echo" 7302
strace_one go 7303 "$B/go/echo_server" "$B/go/echo_server" 7303
strace_one rust-threads 7304 "$B/rust/thread_echo" "$B/rust/thread_echo" 7304
strace_one rust-epoll 7305 "$B/rust/epoll_echo" "$B/rust/epoll_echo" 7305
strace_one rust-tokio 7306 "$B/rust/tokio_echo" "$B/rust/tokio_echo" 7306 2
strace_one py-selectors 7307 "$PY $D/02-concurrent/python/selectors_echo.py" \
	$PY "$D/02-concurrent/python/selectors_echo.py" 7307
strace_one py-asyncio 7308 "$PY $D/02-concurrent/python/asyncio_echo.py" \
	$PY "$D/02-concurrent/python/asyncio_echo.py" 7308
