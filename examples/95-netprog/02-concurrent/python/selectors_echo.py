#!/usr/bin/python3
# SPDX-License-Identifier: BSD-3-Clause
"""selectors_echo.py - event-driven TCP echo server with the selectors module.

    selectors_echo.py PORT

selectors.DefaultSelector is EpollSelector on Linux: register() is
epoll_ctl(ADD), select() is epoll_wait(). Level-triggered, one recv() per
event, pending output kept per connection (the same design as epoll_echo.c).
"""
import selectors
import signal
import socket
import sys

sel = selectors.DefaultSelector()


def accept(ls):
    while True:
        try:
            conn, _ = ls.accept()
        except BlockingIOError:
            return
        conn.setblocking(False)
        sel.register(conn, selectors.EVENT_READ, bytearray())


def service(conn, out, events):
    if events & selectors.EVENT_READ and not out:
        try:
            data = conn.recv(65536)
        except ConnectionError:
            data = b""
        if not data:
            sel.unregister(conn)
            conn.close()
            return
        out += data
    try:
        n = conn.send(out)  # may be a partial write
        del out[:n]
    except BlockingIOError:
        pass
    except ConnectionError:
        sel.unregister(conn)
        conn.close()
        return
    sel.modify(conn, selectors.EVENT_WRITE if out else selectors.EVENT_READ, out)


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: selectors_echo.py PORT")
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    ls = socket.create_server(("", int(sys.argv[1])), family=socket.AF_INET6,
                              dualstack_ipv6=True, backlog=socket.SOMAXCONN)
    ls.setblocking(False)
    sel.register(ls, selectors.EVENT_READ, None)
    print(f"py selectors server ({type(sel).__name__}) on port {sys.argv[1]}",
          flush=True)
    while True:
        for key, events in sel.select():
            if key.data is None:
                accept(key.fileobj)
            else:
                service(key.fileobj, key.data, events)


if __name__ == "__main__":
    main()
