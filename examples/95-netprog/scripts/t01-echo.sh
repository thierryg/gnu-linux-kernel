# SPDX-License-Identifier: BSD-3-Clause
# t01-echo.sh - blocking TCP echo: five servers, five clients, crossed.
# Each language's client talks to the next language's server, over IPv4
# (the server sees an IPv4-mapped address) or IPv6.

topo2
title "servers in namespace srv (10.0.0.1, fd00::1)"
bg c srv "$B/c/tcp_echo" server 7001
bg cpp srv "$B/cpp/tcp_echo" server 7002
bg go srv "$B/go/tcp_echo" server 7003
bg rust srv "$B/rust/tcp_echo" server 7004 2
bg py srv $PY "$D/01-tcp-echo/python/tcp_echo.py" server 7005
for p in 7001 7002 7003 7004 7005; do waitport srv $p; done
nrun srv ss -ltn

title "clients in namespace cli"
nrun cli "$B/c/tcp_echo" client 10.0.0.1 7002 "from C to C++"
nrun cli "$B/cpp/tcp_echo" client 10.0.0.1 7003 "from C++ to Go"
nrun cli "$B/go/tcp_echo" client 10.0.0.1 7004 "from Go to Rust"
nrun cli "$B/rust/tcp_echo" client 10.0.0.1 7005 "from Rust to Python"
nrun cli $PY "$D/01-tcp-echo/python/tcp_echo.py" client 10.0.0.1 7001 "from Python to C"
nrun cli "$B/c/tcp_echo" client fd00::1 7004 "IPv6 from C to Rust"
nrun cli "$B/go/tcp_echo" client fd00::1 7001 "IPv6 from Go to C"
nrun cli "$B/c/tcp_echo" client 10.0.0.1 7999 "nobody listens here"

title "graceful shutdown: SIGTERM (the Rust server stopped by itself after 2 clients)"
for s in c cpp go py; do
	stop $s TERM
done
logof rust
