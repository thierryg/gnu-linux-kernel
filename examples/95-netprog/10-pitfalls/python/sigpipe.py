#!/usr/bin/python3
# SPDX-License-Identifier: BSD-3-Clause
"""sigpipe.py - write twice to a TCP peer that has closed, from Python.

    sigpipe.py HOST PORT

CPython sets SIGPIPE to SIG_IGN at startup: the second send() raises
BrokenPipeError (errno EPIPE). Child processes started with subprocess get
the default disposition back (restore_signals=True).
"""
import signal
import socket
import sys
import time

print(f"py: SIGPIPE disposition: {signal.getsignal(signal.SIGPIPE)!r}")
s = socket.create_connection((sys.argv[1], int(sys.argv[2])))
time.sleep(0.1)
for i in (1, 2):
    try:
        print(f"py: write {i}: {s.send(b'x')} byte(s)")
    except OSError as e:
        print(f"py: write {i}: {type(e).__name__}: {e}")
    time.sleep(0.1)
