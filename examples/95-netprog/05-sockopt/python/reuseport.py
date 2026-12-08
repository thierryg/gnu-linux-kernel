#!/usr/bin/python3
# SPDX-License-Identifier: BSD-3-Clause
"""reuseport.py - SO_REUSEPORT across N worker processes (os.fork).

    reuseport.py PORT NPROC NCONN

Each worker opens its own listener with SO_REUSEPORT, which is also how
Python servers get past the GIL: one interpreter per CPU, one socket each,
the kernel spreading the connections (gunicorn's --reuse-port).
"""
import os
import socket
import sys


def worker(i, port, ready_w):
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEPORT, 1)
    s.bind(("127.0.0.1", port))
    s.listen(4096)
    s.settimeout(1.0)
    os.write(ready_w, b"r")
    n = 0
    try:
        while True:
            c, _ = s.accept()
            c.close()
            n += 1
    except TimeoutError:
        pass
    print(f"py worker {i} (pid {os.getpid()}): {n} connections", flush=True)
    os._exit(0)


def main(port, nproc, nconn):
    r, w = os.pipe()
    for i in range(nproc):
        if os.fork() == 0:
            worker(i, port, w)
    os.close(w)
    for _ in range(nproc):
        os.read(r, 1)
    for _ in range(nconn):
        socket.create_connection(("127.0.0.1", port)).close()
    for _ in range(nproc):
        os.wait()


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit("usage: reuseport.py PORT NPROC NCONN")
    main(*map(int, sys.argv[1:]))
