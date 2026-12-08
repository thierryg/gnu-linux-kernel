#!/usr/bin/python3
# SPDX-License-Identifier: BSD-3-Clause
"""scapy_demo.py - build, send and dissect packets with Scapy.

    scapy_demo.py IFACE TARGET_IP

Scapy builds packets layer by layer with "/", fills every field we leave
out (checksums, lengths, MAC addresses through ARP) and sends them through
an AF_PACKET (layer 2, sendp/srp) or a raw IP socket (layer 3, send/sr).
It needs CAP_NET_RAW, like the raw sockets of this chapter.
"""
import sys

from scapy.all import ARP, ICMP, IP, TCP, UDP, Ether, conf, raw, sr1, srp

conf.verb = 0


def main(iface, target):
    conf.iface = iface
    # 1. a packet is a stack of layers; show() prints every computed field
    p = IP(dst=target, ttl=7) / ICMP(id=0x1234, seq=1) / b"hello scapy"
    p = IP(raw(p))  # build it: the checksums and lengths get their values
    print("built:", p.summary(), f"len={p.len} chksum=0x{p.chksum:04x}",
          f"icmp chksum=0x{p[ICMP].chksum:04x}")
    print("bytes:", raw(p)[:28].hex(" "))
    # 2. ARP at layer 2: who has TARGET?
    ans, _ = srp(Ether(dst="ff:ff:ff:ff:ff:ff") / ARP(pdst=target), timeout=2)
    for _, r in ans:
        print(f"arp:   {r[ARP].psrc} is at {r[ARP].hwsrc}")
    # 3. ICMP echo at layer 3: sr1 sends and returns the first answer
    r = sr1(IP(dst=target) / ICMP(id=0x1234, seq=1) / b"hello scapy", timeout=2)
    print("icmp: ", r.summary() if r else "no answer")
    # 4. TCP SYN to an open and to a closed port: SYN-ACK vs RST-ACK
    for port in (7000, 7999):
        r = sr1(IP(dst=target) / TCP(sport=40000 + port % 1000, dport=port,
                                     flags="S", seq=1000), timeout=2)
        print(f"tcp {port}:", r.sprintf("%IP.src%:%TCP.sport% flags=%TCP.flags% "
                                       "ack=%TCP.ack%") if r else "no answer")
    # 5. UDP to a closed port: ICMP port unreachable quoting our datagram
    r = sr1(IP(dst=target) / UDP(sport=40001, dport=7998) / b"x", timeout=2)
    if r:
        print("udp 7998:", r.summary(), f"type={r[ICMP].type} code={r[ICMP].code}")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit("usage: scapy_demo.py IFACE TARGET_IP")
    main(sys.argv[1], sys.argv[2])
