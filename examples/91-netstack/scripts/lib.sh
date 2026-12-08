# SPDX-License-Identifier: BSD-3-Clause
# lib.sh - helpers sourced by the scripts of examples/91-netstack.
# Every command is printed as "$ cmd" before its output, so the results read
# like a terminal session; a failing command prints its exit status and the
# script goes on (failures are part of what we show).

D=${D:-/work/examples/91-netstack}
B=$D/bin
export PATH=$B:$PATH

run() {
	printf '$'
	for a in "$@"; do	# quote the arguments that need it, for display
		case $a in
		*[[:space:]\"\$\;\|\&\<\>\(\)\{\}\*]* | "") printf " '%s'" "$a" ;;
		*) printf ' %s' "$a" ;;
		esac
	done
	printf '\n'
	"$@" 2>&1 || echo "[exit status $?]"
}

# run a shell command line (pipes, redirections) and show it verbatim
sh_run() {
	printf '$ %s\n' "$1"
	sh -c "$1" 2>&1 || echo "[exit status $?]"
}

# quiet helper: no echo (setup steps that are explained in the text)
q() {
	"$@" >/dev/null 2>&1 || { echo "setup failed: $*"; return 1; }
}

title() {
	printf '\n### %s\n' "$*"
}

# mkns NAME...: create namespaces with loopback up
mkns() {
	for ns in "$@"; do
		ip netns add "$ns"
		ip -n "$ns" link set lo up
	done
}

# ip2mac 10.6.0.2/24 -> 02:00:0a:06:00:02 (reproducible MAC addresses)
ip2mac() {
	# shellcheck disable=SC2046
	printf '02:00:%02x:%02x:%02x:%02x' $(echo "${1%/*}" | tr . ' ')
}

# link NS1 IF1 ADDR1 NS2 IF2 ADDR2: a veth pair between two namespaces, with
# MAC addresses derived from the IPv4 addresses (and so link-local IPv6 too)
link() {
	ip link add "$2" netns "$1" address "$(ip2mac "$3")" type veth \
		peer name "$5" netns "$4" address "$(ip2mac "$6")"
	ip -n "$1" addr add "$3" dev "$2"
	ip -n "$4" addr add "$6" dev "$5"
	ip -n "$1" link set "$2" up
	ip -n "$4" link set "$5" up
}

cleanup_ns() {
	for ns in $(ip netns list | cut -d' ' -f1); do ip netns del "$ns"; done
}

# topo3: h1 (10.0.1.1) -- r (10.0.1.254 | 10.0.2.254) -- h2 (10.0.2.1)
topo3() {
	mkns h1 r h2
	link h1 h1-r 10.0.1.1/24 r r-h1 10.0.1.254/24
	link r r-h2 10.0.2.254/24 h2 h2-r 10.0.2.1/24
	ip -n h1 route add default via 10.0.1.254
	ip -n h2 route add default via 10.0.2.254
}

# stop the background helpers (servers, receivers) started by this script
bgkill() {
	pkill -P $$ 2>/dev/null
	sleep 0.2
}
