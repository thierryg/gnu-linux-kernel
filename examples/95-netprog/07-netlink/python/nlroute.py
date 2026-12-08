#!/usr/bin/python3
# SPDX-License-Identifier: BSD-3-Clause
"""nlroute.py - rtnetlink from Python with a raw AF_NETLINK socket (stdlib).

    nlroute.py dump | monitor N

socket.AF_NETLINK sockets take (pid, groups) addresses; the messages are
packed and unpacked with struct, in native byte order ("=").
"""
import socket
import struct
import sys

NLMSG_ERROR, NLMSG_DONE = 2, 3
RTM_NEWLINK, RTM_DELLINK, RTM_GETLINK = 16, 17, 18
RTM_NEWADDR, RTM_GETADDR = 20, 22
NLM_F_REQUEST, NLM_F_DUMP = 1, 0x300
IFLA_IFNAME, IFLA_MTU, IFA_ADDRESS = 3, 4, 1
RTMGRP_LINK, RTMGRP_IPV4_IFADDR = 1, 0x10


def attrs(b):
    while len(b) >= 4:
        ln, typ = struct.unpack_from("=HH", b)
        if ln < 4:
            return
        yield typ & 0x3FFF, b[4:ln]
        b = b[(ln + 3) & ~3:]


def show(typ, body):
    if typ in (RTM_NEWLINK, RTM_DELLINK):
        _, _, _, index, flags, _ = struct.unpack_from("=BBHiII", body)  # ifinfomsg
        a = dict(attrs(body[16:]))
        name = a.get(IFLA_IFNAME, b"?\0")[:-1].decode()
        mtu = struct.unpack("=I", a[IFLA_MTU])[0] if IFLA_MTU in a else 0
        kind = "link" if typ == RTM_NEWLINK else "dellink"
        print(f"py {kind} {index}: {name} mtu {mtu} {'UP' if flags & 1 else 'DOWN'}",
              flush=True)
    elif typ == RTM_NEWADDR:
        family, plen, _, _, index = struct.unpack_from("=BBBBI", body)  # ifaddrmsg
        for t, v in attrs(body[8:]):
            if t == IFA_ADDRESS:
                print(f"py addr {index}: {socket.inet_ntop(family, v)}/{plen}",
                      flush=True)


def recv_loop(s, limit):
    while True:
        data = s.recv(32768)
        while len(data) >= 16:
            ln, typ, _, _, _ = struct.unpack_from("=IHHII", data)  # nlmsghdr
            if typ in (NLMSG_DONE, NLMSG_ERROR):
                return
            show(typ, data[16:ln])
            limit -= 1
            if limit == 0:
                return
            data = data[(ln + 3) & ~3:]


def main(a):
    if a == ["dump"]:
        s = socket.socket(socket.AF_NETLINK, socket.SOCK_RAW, socket.NETLINK_ROUTE)
        s.bind((0, 0))  # pid 0: let the kernel assign the port ID
        for seq, typ in enumerate((RTM_GETLINK, RTM_GETADDR), 1):
            req = struct.pack("=IHHIIB3x", 20, typ, NLM_F_REQUEST | NLM_F_DUMP, seq, 0,
                              socket.AF_UNSPEC)
            s.send(req)
            recv_loop(s, -1)
    elif len(a) == 2 and a[0] == "monitor":
        s = socket.socket(socket.AF_NETLINK, socket.SOCK_RAW, socket.NETLINK_ROUTE)
        s.bind((0, RTMGRP_LINK | RTMGRP_IPV4_IFADDR))
        print(f"py monitor: waiting for {a[1]} events", flush=True)
        recv_loop(s, int(a[1]))
    else:
        sys.exit("usage: nlroute.py dump | monitor N")


if __name__ == "__main__":
    main(sys.argv[1:])
