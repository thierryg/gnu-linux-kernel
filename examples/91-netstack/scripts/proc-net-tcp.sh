#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# proc-net-tcp.sh - decode /proc/net/tcp (or a file given as $1) without ss:
# addresses are hex in host byte order (little-endian on x86), ports are hex,
# the state is the kernel's enum (01 ESTABLISHED ... 0A LISTEN).
set -eu
f=${1:-/proc/net/tcp}
st() {
	case $1 in
	01) echo ESTABLISHED;; 02) echo SYN_SENT;; 03) echo SYN_RECV;;
	04) echo FIN_WAIT1;; 05) echo FIN_WAIT2;; 06) echo TIME_WAIT;;
	07) echo CLOSE;; 08) echo CLOSE_WAIT;; 09) echo LAST_ACK;;
	0A) echo LISTEN;; 0B) echo CLOSING;; *) echo "$1";;
	esac
}
addr() {	# 0100007F:1B58 -> 127.0.0.1:7000
	h=${1%:*}
	printf '%d.%d.%d.%d:%d' "0x$(echo "$h" | cut -c7-8)" \
		"0x$(echo "$h" | cut -c5-6)" "0x$(echo "$h" | cut -c3-4)" \
		"0x$(echo "$h" | cut -c1-2)" "0x${1#*:}"
}
printf '%-22s %-22s %-12s %s\n' local remote state "uid inode"
tail -n +2 "$f" | while read -r _ l r s _ _ _ uid _ inode _; do
	printf '%-22s %-22s %-12s %s %s\n' "$(addr "$l")" "$(addr "$r")" \
		"$(st "$s")" "$uid" "$inode"
done
