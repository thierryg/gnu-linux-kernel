#!/usr/bin/python3
# SPDX-License-Identifier: BSD-3-Clause
"""filesend.py - socket.sendfile() in Python 3.

    filesend.py HOST PORT FILE

socket.sendfile() (3.5) calls os.sendfile() in a loop when the file is a
regular file and the socket is blocking or has a timeout, and falls back to
send() otherwise; asyncio's loop.sock_sendfile() does the same.
"""
import socket
import sys
import time


def main(host, port, path):
    with open(path, "rb") as f, socket.create_connection((host, port)) as s:
        t0 = time.monotonic()
        n = s.sendfile(f)
        s.shutdown(socket.SHUT_WR)
        s.recv(1)  # the sink closes when it has everything
        ms = (time.monotonic() - t0) * 1e3
        print(f"py send: {n} bytes in {ms:.1f} ms (socket.sendfile)")


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit("usage: filesend.py HOST PORT FILE")
    main(sys.argv[1], int(sys.argv[2]), sys.argv[3])
