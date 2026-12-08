#!/usr/bin/python3
# SPDX-License-Identifier: BSD-3-Clause
"""tcpinfo.py - socket options and TCP_INFO from Python 3 (stdlib).

    tcpinfo.py HOST PORT BYTES [CC]

getsockopt(level, name, buflen) returns raw bytes: struct tcp_info is
decoded with the struct module, using the offsets of <linux/tcp.h>.
"""
import socket
import struct
import sys
import time

# struct tcp_info up to tcpi_delivery_rate (168 bytes): 8 x u8, 24 x u32,
# 4 x u64, 6 x u32, 1 x u64
TCP_INFO_FMT = "8B24I4Q6IQ"
FIELDS = ("state ca_state retransmits probes backoff options wscale flags "
          "rto ato snd_mss rcv_mss unacked sacked lost retrans fackets "
          "last_data_sent last_ack_sent last_data_recv last_ack_recv pmtu "
          "rcv_ssthresh rtt rttvar snd_ssthresh snd_cwnd advmss reordering "
          "rcv_rtt rcv_space total_retrans pacing_rate max_pacing_rate "
          "bytes_acked bytes_received segs_out segs_in notsent_bytes min_rtt "
          "data_segs_in data_segs_out delivery_rate").split()


def main(host, port, total, cc=None):
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_KEEPALIVE, 1)
    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_KEEPIDLE, 60)
    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_KEEPINTVL, 10)
    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_KEEPCNT, 5)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 65536)
    if cc:
        s.setsockopt(socket.IPPROTO_TCP, socket.TCP_CONGESTION, cc.encode())
    s.connect((host, port))
    g = s.getsockopt
    algo = g(socket.IPPROTO_TCP, socket.TCP_CONGESTION, 16).rstrip(b"\0").decode()
    print(f"py: nodelay={g(socket.IPPROTO_TCP, socket.TCP_NODELAY)} "
          f"keepalive={g(socket.SOL_SOCKET, socket.SO_KEEPALIVE)} "
          f"idle={g(socket.IPPROTO_TCP, socket.TCP_KEEPIDLE)} "
          f"intvl={g(socket.IPPROTO_TCP, socket.TCP_KEEPINTVL)} "
          f"cnt={g(socket.IPPROTO_TCP, socket.TCP_KEEPCNT)}")
    print(f"py: SO_SNDBUF set 65536, got {g(socket.SOL_SOCKET, socket.SO_SNDBUF)} "
          f"(doubled); SO_RCVBUF {g(socket.SOL_SOCKET, socket.SO_RCVBUF)}; "
          f"congestion {algo}")
    buf = bytes(65536)
    t0 = time.monotonic()
    left = total
    while left > 0:
        n = min(left, len(buf))
        s.sendall(buf[:n])
        left -= n
    ms = (time.monotonic() - t0) * 1e3
    raw = g(socket.IPPROTO_TCP, socket.TCP_INFO, 256)
    size = struct.calcsize(TCP_INFO_FMT)
    ti = dict(zip(FIELDS, struct.unpack(TCP_INFO_FMT, raw[:size])))
    print(f"py: sent {total} bytes in {ms:.0f} ms; TCP_INFO ({len(raw)} bytes, "
          f"{size} decoded):")
    print(f"py:   rtt={ti['rtt']} us rttvar={ti['rttvar']} us min_rtt={ti['min_rtt']} us "
          f"snd_mss={ti['snd_mss']} pmtu={ti['pmtu']}")
    print(f"py:   snd_cwnd={ti['snd_cwnd']} ssthresh={ti['snd_ssthresh']} "
          f"total_retrans={ti['total_retrans']} lost={ti['lost']} "
          f"unacked={ti['unacked']}")
    print(f"py:   delivery_rate={ti['delivery_rate'] * 8 / 1e6:.1f} Mbit/s "
          f"bytes_acked={ti['bytes_acked']} "
          f"wscale={ti['wscale'] & 15}/{ti['wscale'] >> 4}")
    s.close()


if __name__ == "__main__":
    if len(sys.argv) < 4:
        sys.exit("usage: tcpinfo.py HOST PORT BYTES [CC]")
    main(sys.argv[1], int(sys.argv[2]), int(sys.argv[3]),
         sys.argv[4] if len(sys.argv) > 4 else None)
