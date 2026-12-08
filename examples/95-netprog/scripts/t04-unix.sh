# SPDX-License-Identifier: BSD-3-Clause
# t04-unix.sh - AF_UNIX: SO_PEERCRED, SCM_RIGHTS, abstract names, datagrams.
# A root server opens $SECRET (mode 0600, in a mode 0700 directory: the VM's
# /root is read-only) and passes the open file to a client running as nobody,
# which could not open it by itself.

NOBODY="setpriv --reuid=65534 --regid=65534 --clear-groups"
SECRET=/tmp/netprog-root/secret.txt
mkdir -m 700 /tmp/netprog-root
echo "only root can read this" > $SECRET
chmod 600 $SECRET
ip netns add main	# a fresh namespace: abstract names are per network namespace
ip -n main link set lo up
ip netns add other

title "the file, the users"
run ls -ld /tmp/netprog-root $SECRET
# shellcheck disable=SC2086
run $NOBODY cat $SECRET

title "C server (abstract name), Rust client as nobody"
bg c main "$B/c/unixsock" server @netprog-c $SECRET
nrun main ss -xl
# shellcheck disable=SC2086
nrun main $NOBODY "$B/rust/unixsock" client @netprog-c
logof c

title "Python server (abstract name), Go client as nobody"
bg py main $PY "$D/04-unix/python/unixsock.py" server @netprog-py $SECRET
# shellcheck disable=SC2086
nrun main $NOBODY "$B/go/unixsock" client @netprog-py
logof py

title "Go server (abstract name), C client as nobody"
bg go main "$B/go/unixsock" server @netprog-go $SECRET
# shellcheck disable=SC2086
nrun main $NOBODY "$B/c/unixsock" client @netprog-go
logof go

title "Rust server (path name in /tmp), Python client: as nobody, then as root"
bg rust main "$B/rust/unixsock" server /tmp/netprog-rs.sock $SECRET
run ls -l /tmp/netprog-rs.sock
# shellcheck disable=SC2086
nrun main $NOBODY $PY "$D/04-unix/python/unixsock.py" client /tmp/netprog-rs.sock
nrun main $PY "$D/04-unix/python/unixsock.py" client /tmp/netprog-rs.sock
logof rust

title "abstract names do not cross network namespaces"
bg c2 main "$B/c/unixsock" server @netprog-ns $SECRET
nrun other "$B/c/unixsock" client @netprog-ns
nrun main "$B/c/unixsock" client @netprog-ns
logof c2

title "SOCK_DGRAM keeps message boundaries"
run "$B/c/unixsock" dgram /tmp/netprog-dg.sock
run "$B/go/unixsock" dgram @netprog-dg-go
run "$B/rust/unixsock" dgram @netprog-dg-rs
run $PY "$D/04-unix/python/unixsock.py" dgram @netprog-dg-py
