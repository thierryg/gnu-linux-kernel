#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# protos.sh - which protocols does the running kernel offer? Prints the
#             registered transport protocols (struct proto, /proc/net/protocols)
#             with the size of their socket structure, and tries to open one
#             socket per address family of the 2007 list to see which are
#             available (built in, or loaded on demand as net-pf-N modules).
set -eu
echo "== /proc/net/protocols (struct proto registered with proto_register())"
awk 'NR == 1 { print "protocol   size" } NR > 1 { printf "%-10s %5s\n", $1, $2 }' \
	/proc/net/protocols
echo "== socket() per address family (python3 socket module)"
python3 - <<'PY'
import socket
fams = [("AF_UNIX", 1, socket.SOCK_DGRAM), ("AF_INET", 2, socket.SOCK_DGRAM),
        ("AF_AX25", 3, socket.SOCK_SEQPACKET), ("AF_IPX", 4, socket.SOCK_DGRAM),
        ("AF_APPLETALK", 5, socket.SOCK_DGRAM), ("AF_X25", 9, socket.SOCK_SEQPACKET),
        ("AF_INET6", 10, socket.SOCK_DGRAM), ("AF_DECnet", 12, socket.SOCK_SEQPACKET),
        ("AF_NETLINK", 16, socket.SOCK_RAW), ("AF_PACKET", 17, socket.SOCK_RAW),
        ("AF_ATMPVC", 8, socket.SOCK_DGRAM), ("AF_CAN", 29, socket.SOCK_RAW),
        ("AF_VSOCK", 40, socket.SOCK_STREAM), ("AF_XDP", 44, socket.SOCK_RAW)]
for name, num, typ in fams:
    try:
        socket.socket(num, typ, 0).close()
        res = "ok"
    except OSError as e:
        res = e.strerror
    print(f"{name:<13} {num:>2}  {res}")
PY
