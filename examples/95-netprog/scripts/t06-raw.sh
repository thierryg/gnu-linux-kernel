# SPDX-License-Identifier: BSD-3-Clause
# t06-raw.sh - raw ICMP sockets, ping sockets, AF_PACKET sniffers, Scapy.

topo2
NOBODY="setpriv --reuid=65534 --regid=65534 --clear-groups"

title "ICMP echo with a raw socket (root: CAP_NET_RAW)"
nrun cli "$B/c/ping" raw 10.0.0.1 2
nrun cli "$B/go/raw" ping raw 10.0.0.1 2
nrun cli $PY "$D/06-raw/python/raw.py" ping raw 10.0.0.1 2
# shellcheck disable=SC2086
nrun cli $NOBODY "$B/c/ping" raw 10.0.0.1 1

title "ping sockets as nobody (gid 65534): net.ipv4.ping_group_range decides"
nrun cli sysctl net.ipv4.ping_group_range
# shellcheck disable=SC2086
nrun cli $NOBODY "$B/c/ping" dgram 10.0.0.1 1
nrun cli sysctl -w net.ipv4.ping_group_range="0 2147483647"
for p in "$B/c/ping dgram" "$B/go/raw ping dgram" "$B/rust/raw ping" \
	"$PY $D/06-raw/python/raw.py ping dgram"; do
	# shellcheck disable=SC2086
	nrun cli $NOBODY $p 10.0.0.1 2
done

title "AF_PACKET sniffers on srv's veth0 while cli pings (4 frames each)"
for s in "c:$B/c/sniff veth0" "go:$B/go/raw sniff veth0" "rust:$B/rust/raw sniff veth0" \
	"py:$PY $D/06-raw/python/raw.py sniff veth0"; do
	lang=${s%%:*}	# not "name": bg() uses that variable
	# shellcheck disable=SC2086
	bg sn$lang srv ${s#*:} 4
	sleep 1		# Python needs time to start: the frames must not come first
	ip netns exec cli ping -c 2 -i 0.2 -q 10.0.0.1 > /dev/null
	logof sn$lang
done

title "Scapy: build, send, dissect (from cli to srv, a TCP server on 7000)"
bg echo srv "$B/c/tcp_echo" server 7000
nrun cli $PY "$D/06-raw/python/scapy_demo.py" veth1 10.0.0.1
stop echo
