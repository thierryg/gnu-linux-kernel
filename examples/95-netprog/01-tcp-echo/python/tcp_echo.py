#!/usr/bin/python3
# SPDX-License-Identifier: BSD-3-Clause
"""tcp_echo.py - blocking TCP echo server and client in Python 3 (stdlib).

    tcp_echo.py server PORT [MAXCONN] | client HOST PORT MESSAGE

The socket module is a thin layer over the C API: the same calls, errors
become OSError subclasses (ConnectionResetError, ...), and the file
descriptor is closed by the context manager. socket.create_server() wraps
socket/setsockopt/bind/listen and handles dual stack; the server below does
it by hand to show the steps. Python retries system calls on EINTR (PEP 475)
unless the signal handler raises, which is how SIGTERM stops accept() here.
"""
import signal
import socket
import sys


class Stop(Exception):
    pass


def on_signal(signum, frame):
    raise Stop()  # raised inside the blocking accept()/recv()


def server(port, maxconn):
    signal.signal(signal.SIGTERM, on_signal)
    signal.signal(signal.SIGINT, on_signal)
    served = 0
    with socket.socket(socket.AF_INET6, socket.SOCK_STREAM) as ls:
        ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        ls.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 0)
        ls.bind(("::", port))
        ls.listen(socket.SOMAXCONN)
        print(f"py server: listening on [::]:{port}", flush=True)
        try:
            while maxconn == 0 or served < maxconn:
                conn, peer = ls.accept()
                with conn:
                    host, cport = peer[:2]  # AF_INET6 peers are 4-tuples
                    note = " (IPv4-mapped)" if host.startswith("::ffff:") else ""
                    print(f"py server: connection from [{host}]:{cport}{note}",
                          flush=True)
                    while data := conn.recv(4096):
                        conn.sendall(data)  # sendall loops over short writes
                served += 1
            what = "done"
        except Stop:
            what = "signal received, exiting"
    print(f"py server: {what} after {served} connection(s)", flush=True)


def client(host, port, msg):
    # create_connection(): getaddrinfo() + try each address, like the C client
    with socket.create_connection((host, port)) as s:
        print(f"py client: {s.getsockname()[:2]} -> {s.getpeername()[:2]}")
        s.sendall(msg.encode())
        s.shutdown(socket.SHUT_WR)
        chunks = []
        while data := s.recv(4096):
            chunks.append(data)
        echo = b"".join(chunks).decode()
        print(f"py client: echo {echo!r} ({len(echo)} bytes)")


def main():
    a = sys.argv
    if len(a) >= 3 and a[1] == "server":
        server(int(a[2]), int(a[3]) if len(a) > 3 else 0)
    elif len(a) == 5 and a[1] == "client":
        client(a[2], int(a[3]), a[4])
    else:
        sys.exit("usage: tcp_echo.py server PORT [MAXCONN] | client HOST PORT MSG")


if __name__ == "__main__":
    main()
