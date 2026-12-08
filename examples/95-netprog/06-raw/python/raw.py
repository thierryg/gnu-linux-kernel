#!/usr/bin/python3
# SPDX-License-Identifier: BSD-3-Clause
"""raw.py - ICMP ping (raw socket or ping socket) and AF_PACKET sniffer.

    raw.py ping raw|dgram HOST COUNT | sniff IFNAME COUNT

The socket module exposes SOCK_RAW, IPPROTO_ICMP and AF_PACKET directly;
headers are built and parsed with the struct module ("!" = network order).
"""
import os
import socket
import struct
import sys
import time


def csum(b):
    if len(b) % 2:
        b += b"\0"
    s = sum(struct.unpack(f"!{len(b) // 2}H", b))
    s = (s >> 16) + (s & 0xFFFF)
    s += s >> 16
    return ~s & 0xFFFF


def ping(mode, host, count):
    kind = socket.SOCK_RAW if mode == "raw" else socket.SOCK_DGRAM
    try:
        s = socket.socket(socket.AF_INET, kind, socket.IPPROTO_ICMP)
    except PermissionError as e:
        print(f"py ping {mode}: socket: {e.strerror} (uid {os.getuid()}, "
              f"gid {os.getgid()})")
        return
    s.settimeout(1)
    ident = os.getpid() & 0xFFFF
    for seq in range(1, count + 1):
        payload = b"netprog ping payload".ljust(56, b"\0")
        hdr = struct.pack("!BBHHH", 8, 0, 0, ident, seq)
        pkt = struct.pack("!BBHHH", 8, 0, csum(hdr + payload), ident, seq) + payload
        t0 = time.monotonic()
        s.sendto(pkt, (host, 0))
        while True:
            try:
                data = s.recv(1500)
            except TimeoutError:
                print(f"py ping {mode}: seq {seq}: timeout")
                break
            off = (data[0] & 0x0F) * 4 if mode == "raw" else 0  # IPv4 IHL
            typ, _, _, rid, rseq = struct.unpack("!BBHHH", data[off:off + 8])
            if typ != 0 or rseq != seq or (mode == "raw" and rid != ident):
                continue
            ms = (time.monotonic() - t0) * 1e3
            print(f"py ping {mode}: {len(data)} bytes from {host}: id={rid} "
                  f"seq={seq} time={ms:.3f} ms")
            break


def sniff(ifname, count):
    ETH_P_ALL = 0x0003
    s = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(ETH_P_ALL))
    s.bind((ifname, ETH_P_ALL))
    s.settimeout(3)
    kinds = ["in-host", "broadcast", "multicast", "other-host", "outgoing"]
    for _ in range(count):
        try:
            f, addr = s.recvfrom(2048)  # addr = (ifname, proto, pkttype, ...)
        except TimeoutError:
            break
        dst, src, typ = struct.unpack("!6s6sH", f[:14])
        line = (f"py {kinds[addr[2] % 5]:<10} {src.hex(':')} > {dst.hex(':')} "
                f"type 0x{typ:04x} len {len(f)}")
        if typ == 0x0800:
            ttl, proto = f[22], f[23]
            sa, da = socket.inet_ntoa(f[26:30]), socket.inet_ntoa(f[30:34])
            line += f": IPv4 {sa} > {da} proto {proto} ttl {ttl}"
        print(line, flush=True)


if __name__ == "__main__":
    a = sys.argv[1:]
    if len(a) == 4 and a[0] == "ping":
        ping(a[1], a[2], int(a[3]))
    elif len(a) == 3 and a[0] == "sniff":
        sniff(a[1], int(a[2]))
    else:
        sys.exit("usage: raw.py ping raw|dgram HOST COUNT | sniff IFNAME COUNT")
