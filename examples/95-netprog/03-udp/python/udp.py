#!/usr/bin/python3
# SPDX-License-Identifier: BSD-3-Clause
"""udp.py - UDP in Python 3 (stdlib): same commands as udp.c.

    udp.py server PORT N | client HOST PORT MSG | mrecv GROUP PORT IFADDR N
    udp.py msend GROUP PORT IFADDR MSG | bsend BCAST PORT MSG

Socket options are set with setsockopt() exactly as in C; structures such
as struct ip_mreq are packed by hand with inet_aton() (4 + 4 bytes).
"""
import socket
import sys


def receive(s, n, echo):
    s.settimeout(5)  # O_NONBLOCK + poll() inside CPython, not SO_RCVTIMEO
    for _ in range(n):
        data, peer = s.recvfrom(2048)  # TimeoutError after 5 s
        print(f"py: {len(data)} bytes from {peer[0]}:{peer[1]}: {data.decode()}",
              flush=True)
        if echo:
            s.sendto(data, peer)


def main(a):
    udp = lambda: socket.socket(socket.AF_INET, socket.SOCK_DGRAM)  # noqa: E731
    if len(a) == 3 and a[0] == "server":
        s = udp()
        s.bind(("0.0.0.0", int(a[1])))
        print(f"py: udp server on 0.0.0.0:{a[1]}", flush=True)
        receive(s, int(a[2]), True)
    elif len(a) == 4 and a[0] == "client":
        s = udp()
        s.connect((a[1], int(a[2])))  # connected UDP
        s.settimeout(1)
        s.send(a[3].encode())
        try:
            print(f"py client: reply {s.recv(2048).decode()!r} from {a[1]}:{a[2]}")
        except OSError as e:  # ConnectionRefusedError, TimeoutError
            print(f"py client: {e.__class__.__name__}: {e}")
    elif len(a) == 5 and a[0] == "mrecv":
        s = udp()
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.bind(("0.0.0.0", int(a[2])))
        mreq = socket.inet_aton(a[1]) + socket.inet_aton(a[3])  # struct ip_mreq
        s.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, mreq)
        print(f"py: joined {a[1]} on {a[3]}, port {a[2]}", flush=True)
        receive(s, int(a[4]), False)
    elif len(a) == 5 and a[0] == "msend":
        s = udp()
        s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton(a[3]))
        s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 1)
        s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_LOOP, 0)
        s.sendto(a[4].encode(), (a[1], int(a[2])))
        print(f"py: sent {a[4]!r} to {a[1]}:{a[2]} via {a[3]}")
    elif len(a) == 4 and a[0] == "bsend":
        s = udp()
        s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        s.sendto(a[3].encode(), (a[1], int(a[2])))
        print(f"py: broadcast {a[3]!r} to {a[1]}:{a[2]}")
    else:
        sys.exit("usage: see the docstring of udp.py")


if __name__ == "__main__":
    main(sys.argv[1:])
