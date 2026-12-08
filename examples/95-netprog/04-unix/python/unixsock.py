#!/usr/bin/python3
# SPDX-License-Identifier: BSD-3-Clause
"""unixsock.py - AF_UNIX in Python 3: same commands as unixsock.c.

    unixsock.py server PATH FILE | client PATH | dgram PATH

Abstract names are strings starting with "\\0". socket.send_fds() and
socket.recv_fds() (Python 3.9) wrap sendmsg/recvmsg with SCM_RIGHTS;
SO_PEERCRED returns the raw struct ucred, unpacked with struct ("3i").
"""
import os
import socket
import struct
import sys


def addr(path):
    if path.startswith("@"):
        return "\0" + path[1:]
    return path


def server(path, file):
    if not path.startswith("@") and os.path.exists(path):
        os.unlink(path)
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as ls:
        ls.bind(addr(path))
        ls.listen()
        print(f"py server: listening on {path}", flush=True)
        c, _ = ls.accept()
        with c:
            raw = c.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED,
                               struct.calcsize("3i"))
            pid, uid, gid = struct.unpack("3i", raw)
            print(f"py server: peer pid={pid} uid={uid} gid={gid}")
            with open(file, "rb") as f:
                socket.send_fds(c, [b"F"], [f.fileno()])
                print(f"py server: sent fd {f.fileno()} ({file})")
    if not path.startswith("@"):
        os.unlink(path)


def client(path):
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
        s.connect(addr(path))
        msg, fds, flags, _ = socket.recv_fds(s, 1, 1)
        with os.fdopen(fds[0], "r") as f:
            print(f"py client: uid {os.getuid()} got fd {fds[0]}, read: {f.read()}",
                  end="")


def dgram(path):
    if not path.startswith("@") and os.path.exists(path):
        os.unlink(path)
    with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as r, \
         socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as s:
        r.bind(addr(path))
        for m in (b"one", b"a longer second message", b"3"):
            s.sendto(m, addr(path))
        for i in range(3):
            data = r.recv(256)
            print(f"py dgram: message {i}: {len(data)} bytes {data!r}")
    if not path.startswith("@"):
        os.unlink(path)


if __name__ == "__main__":
    a = sys.argv[1:]
    if len(a) == 3 and a[0] == "server":
        server(a[1], a[2])
    elif len(a) == 2 and a[0] == "client":
        client(a[1])
    elif len(a) == 2 and a[0] == "dgram":
        dgram(a[1])
    else:
        sys.exit("usage: unixsock.py server PATH FILE | client PATH | dgram PATH")
