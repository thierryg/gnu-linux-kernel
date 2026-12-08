#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""ra_send.py - send ICMPv6 Router Advertisements (RFC 4861) with one
prefix (A flag set) so that hosts on the link run SLAAC (RFC 4862). A tiny
stand-in for radvd, which the lab image does not have.
   ra_send.py IFNAME PREFIX/64 [COUNT]"""
import ipaddress
import socket
import struct
import sys
import time

ifname, prefix = sys.argv[1], ipaddress.IPv6Network(sys.argv[2])
count = int(sys.argv[3]) if len(sys.argv) > 3 else 3
with open(f"/sys/class/net/{ifname}/address") as f:
    mac = bytes.fromhex(f.read().strip().replace(":", ""))

# type 134, code 0, checksum 0 (the kernel fills it for raw ICMPv6 sockets),
# cur hop limit 64, flags 0 (no DHCPv6), router lifetime 1800 s,
# reachable time 0, retrans timer 0 (unspecified)
ra = struct.pack("!BBHBBHII", 134, 0, 0, 64, 0, 1800, 0, 0)
ra += struct.pack("!BB", 1, 1) + mac               # source link-layer address
ra += struct.pack("!BBBBIII", 3, 4, prefix.prefixlen,
                  0xC0,                            # L (on-link) + A (autonomous)
                  86400, 14400, 0) + prefix.network_address.packed

s = socket.socket(socket.AF_INET6, socket.SOCK_RAW, socket.IPPROTO_ICMPV6)
s.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_MULTICAST_HOPS, 255)  # RFC 4861
s.setsockopt(socket.SOL_SOCKET, socket.SO_BINDTODEVICE, ifname.encode())
scope = socket.if_nametoindex(ifname)
for i in range(count):
    s.sendto(ra, ("ff02::1", 0, 0, scope))            # all-nodes multicast
    print(f"ra_send: RA {i + 1}/{count} on {ifname}: prefix {prefix}")
    time.sleep(0.5)
