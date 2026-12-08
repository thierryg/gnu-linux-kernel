# SPDX-License-Identifier: BSD-3-Clause
# t08-zerocopy.sh - sendfile, splice, MSG_ZEROCOPY, io_uring.

topo2
F=/tmp/netprog-64M.bin
head -c 64M /dev/urandom > $F
cat $F > /dev/null	# in the page cache, like a hot file on a server

title "64 MiB file, cli -> srv, four C strategies"
bg sink srv "$B/c/zc" sink 7800 11
for m in rw sendfile splice zerocopy; do
	nrun cli "$B/c/zc" send 10.0.0.1 7800 $F $m
done

title "the same transfer from Go, Rust and Python (runtime libraries choose)"
nrun cli "$B/go/gocopy" send 10.0.0.1 7800 $F
nrun cli "$B/rust/filesend" 10.0.0.1 7800 $F
nrun cli "$B/rust/filesend" 10.0.0.1 7800 $F sendfile
nrun cli $PY "$D/08-zerocopy/python/filesend.py" 10.0.0.1 7800 $F

title "which system calls did they make? strace -c"
TR=trace=read,write,sendfile,splice,copy_file_range,sendto,sendmsg
for p in "$B/go/gocopy send" "$B/rust/filesend" \
	"$PY $D/08-zerocopy/python/filesend.py"; do
	printf '[cli] $ strace -f -c -e %s %s 10.0.0.1 7800 %s\n' "$TR" "$p" "$F"
	# shellcheck disable=SC2086
	ip netns exec cli strace -f -c -e $TR -o "$LOGS/strace-c" $p 10.0.0.1 7800 $F \
		> /dev/null
	cat "$LOGS/strace-c"
done
logof sink

title "Go proxy: io.Copy between two TCP connections = splice()"
bg sink2 srv "$B/c/zc" sink 7801 1
bg proxy cli strace -f -qq -e trace=splice,read,write -o "$LOGS/st-proxy" \
	"$B/go/gocopy" proxy 7802 10.0.0.1 7801
nrun cli "$B/c/zc" send 127.0.0.1 7802 $F sendfile
logof proxy
logof sink2
printf '[cli] strace of the proxy: system calls per name\n'
sed -n 's/^[0-9]* *\([a-z_0-9]*\)(.*/\1/p' "$LOGS/st-proxy" | sort | uniq -c
grep -m 3 'splice(' "$LOGS/st-proxy"

title "MSG_ZEROCOPY over loopback, in one namespace"
bg sink3 cli "$B/c/zc" sink 7803 1
nrun cli "$B/c/zc" send 127.0.0.1 7803 $F zerocopy
logof sink3

title "io_uring echo server under load (16 connections, 2 s, 64-byte messages)"
bg uring srv "$B/c/uring_echo" 7804
nrun cli "$B/loadgen" 10.0.0.1 7804 16 2 64
stop uring
