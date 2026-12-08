#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""kdb-drive.py SOCKET CMD... - type commands at a kdb> prompt on a
serial port exposed by QEMU as a UNIX socket, and print the session."""
import socket, sys, time, os
path = sys.argv[1]
cmds = sys.argv[2:]
for _ in range(300):
    if os.path.exists(path): break
    time.sleep(0.1)
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
s.connect(path)
s.settimeout(60)
buf = b""
def until(tok, t=60):
    global buf
    end = time.time() + t
    while tok not in buf and time.time() < end:
        try:
            d = s.recv(4096)
        except socket.timeout:
            break
        if not d: break
        buf += d
    out, sep, rest = buf.partition(tok)
    buf = rest
    sys.stdout.write((out + sep).decode(errors="replace").replace("\r", ""))
    sys.stdout.flush()
until(b"kdb>")
for c in cmds:
    s.sendall(c.encode() + b"\r")
    if c == "kgdb":
        # switch to the gdb remote protocol: the debugger takes over
        time.sleep(0.5)
        break
    if c == "go":
        s.settimeout(1.5)
        until(b"\nnever\n", 1.5)
        break
    until(b"kdb>", 20)
print()
