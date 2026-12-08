# SPDX-License-Identifier: BSD-3-Clause
# lib.sh - helpers sourced by the scripts of examples/95-netprog (run in the VM).
# Every command is printed as "$ cmd" before its output, so the results read
# like a terminal session. Commands run inside a namespace are shown as
# "[ns] $ cmd". Background servers log to a file, shown after the clients.

D=${D:-/work/examples/95-netprog}
B=$D/bin
PY=/usr/bin/python3	# not /opt/venv's python3: scapy and pyroute2 are Debian packages
LOGS=/tmp/netprog-logs
mkdir -p "$LOGS"

title() {
	printf '\n### %s\n' "$*"
}

show() {	# print a command line, quoting what needs it
	for a in "$@"; do
		case $a in
		*[[:space:]\"\$\;\|\&\<\>\(\)\{\}\*]* | "") printf " '%s'" "$a" ;;
		*) printf ' %s' "$a" ;;
		esac
	done
	printf '\n'
}

run() {		# run COMMAND... and show it
	printf '$'
	show "$@"
	"$@" 2>&1 || echo "[exit status $?]"
}

nrun() {	# nrun NS COMMAND...: run in a network namespace
	ns=$1
	shift
	printf '[%s] $' "$ns"
	show "$@"
	ip netns exec "$ns" "$@" 2>&1 || echo "[exit status $?]"
}

sh_run() {	# a shell command line (pipes, redirections), shown verbatim
	printf '$ %s\n' "$1"
	sh -c "$1" 2>&1 || echo "[exit status $?]"
}

bg() {		# bg NAME NS COMMAND...: background server, output to $LOGS/NAME
	name=$1 ns=$2
	shift 2
	printf '[%s] $' "$ns"
	show "$@"
	printf '  (background, log %s)\n' "$name"
	ip netns exec "$ns" "$@" > "$LOGS/$name" 2>&1 &
	eval "PID_$name=\$!"
	sleep "${BG_WAIT:-1}"
}

waitport() {	# waitport NS PORT [-u]: wait (10 s at most) for a listener on PORT
	n=0
	while ! ip netns exec "$1" ss -Hln ${3:--t} "sport = :$2" | grep -q .; do
		[ $n -ge 100 ] && { echo "(nothing listens on port $2 after 10 s)"; \
			return 1; }
		sleep 0.1
		n=$((n + 1))
	done
}

stop() {	# stop NAME [SIGNAL]: signal a background server, wait, show its log
	eval "pid=\$PID_$1"
	kill -"${2:-TERM}" "$pid" 2>/dev/null
	wait "$pid" 2>/dev/null
	logof "$1"
}

logof() {	# show the log of a background server that exits by itself
	eval "pid=\$PID_$1"
	n=0
	while kill -0 "$pid" 2>/dev/null && [ $n -lt 50 ]; do	# 5 s at most
		sleep 0.1
		n=$((n + 1))
	done
	kill -0 "$pid" 2>/dev/null && { echo "($1 still running after 5 s: killed)"; \
		kill "$pid"; }
	wait "$pid" 2>/dev/null
	printf -- '--- log of %s:\n' "$1"
	cat "$LOGS/$1"
}

# the standard topology: two namespaces, one veth pair
#   srv  veth0 10.0.0.1/24 fd00::1/64  <-->  cli  veth1 10.0.0.2/24 fd00::2/64
topo2() {
	ip netns add srv
	ip netns add cli
	ip -n srv link set lo up
	ip -n cli link set lo up
	ip link add veth0 netns srv type veth peer name veth1 netns cli
	ip -n srv addr add 10.0.0.1/24 dev veth0
	ip -n cli addr add 10.0.0.2/24 dev veth1
	ip -n srv addr add fd00::1/64 dev veth0 nodad
	ip -n cli addr add fd00::2/64 dev veth1 nodad
	ip -n srv link set veth0 up
	ip -n cli link set veth1 up
}

# a LAN: bridge br0 in the root namespace and hosts h1..hN (10.0.1.K/24)
topo_lan() {
	ip link add br0 type bridge
	ip link set br0 up
	for k in $(seq 1 "$1"); do
		ip netns add "h$k"
		ip -n "h$k" link set lo up
		ip link add "p$k" type veth peer name eth0 netns "h$k"
		ip link set "p$k" master br0 up
		ip -n "h$k" addr add "10.0.1.$k/24" brd + dev eth0
		ip -n "h$k" link set eth0 up
	done
}

cleanup() {
	for ns in $(ip netns list | cut -d' ' -f1); do
		ip netns del "$ns"
	done
	ip link del br0 2>/dev/null || true
}
