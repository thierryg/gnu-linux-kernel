# SPDX-License-Identifier: BSD-3-Clause
# t07-netlink.sh - rtnetlink from C (raw, libmnl), C++ (libnl), Go, Rust,
# Python (raw, pyroute2): dump, add an address, follow events.

ip netns add nl
ip -n nl link set lo up
ip -n nl link add v0 type veth peer name v1
ip -n nl addr add 10.7.0.254/24 dev v0

title "dumps: links and addresses"
nrun nl "$B/c/nl_route" dump
nrun nl "$B/c/mnl_route" links
nrun nl "$B/cpp/libnl_route" show
nrun nl "$B/go/nlroute" dump
nrun nl "$B/rust/nlroute" dump
nrun nl $PY "$D/07-netlink/python/nlroute.py" dump
nrun nl $PY "$D/07-netlink/python/pyroute2_demo.py" show

title "RTM_NEWADDR: add one address per library, then a duplicate"
nrun nl "$B/c/nl_route" addaddr v0 10.7.0.1/24
nrun nl "$B/c/nl_route" addaddr v0 10.7.0.1/24
nrun nl "$B/c/nl_route" addaddr nosuch0 10.7.0.1/24
nrun nl "$B/c/mnl_route" addaddr v0 10.7.0.2/24
nrun nl "$B/c/mnl_route" addaddr v0 10.7.0.2/24
nrun nl "$B/cpp/libnl_route" addaddr v0 10.7.0.3/24
nrun nl "$B/cpp/libnl_route" addaddr v0 10.7.0.3/24
nrun nl "$B/go/nlroute" addaddr v0 10.7.0.4/24
nrun nl "$B/go/nlroute" addaddr v0 10.7.0.4/24
nrun nl $PY "$D/07-netlink/python/pyroute2_demo.py" addaddr v0 10.7.0.5/24
nrun nl $PY "$D/07-netlink/python/pyroute2_demo.py" addaddr v0 10.7.0.5/24
nrun nl ip -br addr show dev v0

title "monitors: RTMGRP_LINK + RTMGRP_IPV4_IFADDR while a script changes v1"
bg mc nl timeout 15 "$B/c/nl_route" monitor 3
bg mgo nl timeout 15 "$B/go/nlroute" monitor 3
bg mrust nl timeout 15 "$B/rust/nlroute" monitor 3
bg mpy nl timeout 15 $PY "$D/07-netlink/python/nlroute.py" monitor 3
bg mpr nl timeout 15 $PY "$D/07-netlink/python/pyroute2_demo.py" monitor 3
sleep 2		# pyroute2 takes a while to import
nrun nl ip link set v1 up
nrun nl ip addr add 10.7.0.200/24 dev v1
nrun nl ip link set v1 down
for m in mc mgo mrust mpy mpr; do logof $m; done
