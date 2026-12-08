# SPDX-License-Identifier: BSD-3-Clause
# t03-udp.sh - UDP on a small LAN: a bridge and six hosts h1..h6 (10.0.1.1-6).
#  1. unicast echo, each language's client to the next language's server
#  2. connected UDP to a closed port: the ICMP error comes back as ECONNREFUSED
#  3. multicast 239.1.2.3:9100: five receivers (one per language), five senders
#  4. broadcast 10.0.1.255, with and without SO_BROADCAST
#  5. sendto vs sendmmsg vs UDP GSO, recvmmsg with and without UDP GRO

topo_lan 6
# the receivers give up after 5 s without traffic: start them quickly, then
# give the Python ones time to import their modules
BG_WAIT=0.2
title "1. unicast echo"
bg c h2 "$B/c/udp" server 9001 1
bg cpp h3 "$B/cpp/udp" server 9002 1
bg go h4 "$B/go/udp" server 9003 1
bg rust h5 "$B/rust/udp" server 9004 1
bg py h6 $PY "$D/03-udp/python/udp.py" server 9005 1
sleep 1.5
nrun h1 "$B/c/udp" client 10.0.1.3 9002 "C to C++"
nrun h1 "$B/cpp/udp" client 10.0.1.4 9003 "C++ to Go"
nrun h1 "$B/go/udp" client 10.0.1.5 9004 "Go to Rust"
nrun h1 "$B/rust/udp" client 10.0.1.6 9005 "Rust to Python"
nrun h1 $PY "$D/03-udp/python/udp.py" client 10.0.1.2 9001 "Python to C"
for s in c cpp go rust py; do logof $s; done

title "2. connected UDP socket, nobody on the port"
nrun h1 "$B/c/udp" client 10.0.1.2 9999 hello
nrun h1 "$B/cpp/udp" client 10.0.1.2 9999 hello
nrun h1 "$B/go/udp" client 10.0.1.2 9999 hello
nrun h1 "$B/rust/udp" client 10.0.1.2 9999 hello
nrun h1 $PY "$D/03-udp/python/udp.py" client 10.0.1.2 9999 hello

title "3. multicast group 239.1.2.3, port 9100"
bg mc h2 "$B/c/udp" mrecv 239.1.2.3 9100 10.0.1.2 5
bg mcpp h3 "$B/cpp/udp" mrecv 239.1.2.3 9100 10.0.1.3 5
bg mgo h4 "$B/go/udp" mrecv 239.1.2.3 9100 10.0.1.4 5
bg mrust h5 "$B/rust/udp" mrecv 239.1.2.3 9100 10.0.1.5 5
bg mpy h6 $PY "$D/03-udp/python/udp.py" mrecv 239.1.2.3 9100 10.0.1.6 5
sleep 1.5
nrun h2 ip maddr show dev eth0
nrun h1 "$B/c/udp" msend 239.1.2.3 9100 10.0.1.1 "multicast from C"
nrun h1 "$B/cpp/udp" msend 239.1.2.3 9100 10.0.1.1 "multicast from C++"
nrun h1 "$B/go/udp" msend 239.1.2.3 9100 10.0.1.1 "multicast from Go"
nrun h1 "$B/rust/udp" msend 239.1.2.3 9100 10.0.1.1 "multicast from Rust"
nrun h1 $PY "$D/03-udp/python/udp.py" msend 239.1.2.3 9100 10.0.1.1 \
	"multicast from Python"
for s in mc mcpp mgo mrust mpy; do logof $s; done

title "4. broadcast to 10.0.1.255:9200"
bg bc h2 "$B/c/udp" server 9200 4
nrun h1 "$B/c/udp" bsend 10.0.1.255 9200 "no SO_BROADCAST" noopt
nrun h1 "$B/c/udp" bsend 10.0.1.255 9200 "broadcast from C"
nrun h1 "$B/go/udp" bsend 10.0.1.255 9200 "broadcast from Go"
nrun h1 "$B/rust/udp" bsend 10.0.1.255 9200 "broadcast from Rust"
nrun h1 $PY "$D/03-udp/python/udp.py" bsend 10.0.1.255 9200 "broadcast from Python"
logof bc

title "5. 50,000 datagrams of 1400 bytes, h1 -> h2"
for mode in single mmsg gso; do
	for gro in "" gro; do
		bg batch h2 "$B/c/udp_batch" recv 9300 $gro
		nrun h1 "$B/c/udp_batch" send 10.0.1.2 9300 50000 $mode
		logof batch
	done
done
