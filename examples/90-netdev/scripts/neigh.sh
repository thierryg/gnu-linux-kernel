#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# neigh.sh - the neighbour (ARP) subsystem seen from user space, on vnic0
#            (topo.sh up vnic-root: vnic0 10.9.0.1 in the root netns,
#            vnic1 10.9.0.2 in ns2).
#
#   neigh.sh USERPROG_DIR
set -u
U=$1
x() { echo "\$ $*"; sh -c "$*" 2>&1; }

x "ip neigh flush dev vnic0"
# capture the ARP exchange with the AF_PACKET sniffer (BPF filter "arp")
$U/afpsniff -i vnic0 -a -c 2 -t 3 > /tmp/arp.txt &
sleep 0.3
x "ping -c 1 -W 1 10.9.0.2 | grep -E 'bytes from|loss'"
wait
echo "\$ afpsniff -i vnic0 -a -c 2"
cat /tmp/arp.txt
x "ip neigh show dev vnic0"
x "ip -s neigh show dev vnic0"
x "cat /proc/net/arp"
echo "--- an address nobody answers for: INCOMPLETE, then FAILED"
x "ping -c 1 -W 1 10.9.0.99 | grep -E 'loss'"
x "ip neigh show 10.9.0.99 dev vnic0"
sleep 3
x "ip neigh show 10.9.0.99 dev vnic0"
echo "--- a static entry, never expires"
x "ip neigh add 10.9.0.50 lladdr 02:00:00:00:00:50 nud permanent dev vnic0"
x "ip neigh show dev vnic0"
echo "--- per-device parameters (/proc/sys/net/ipv4/neigh/vnic0) and table limits"
x "cd /proc/sys/net/ipv4/neigh/vnic0 && grep -H . base_reachable_time_ms \
gc_stale_time delay_first_probe_time mcast_solicit ucast_solicit app_solicit \
unres_qlen_bytes locktime | sed 's|^|vnic0/|'"
x "grep -H . /proc/sys/net/ipv4/neigh/default/gc_thresh* | sed 's|.*/neigh/||'"
x "ip ntable show name arp_cache dev vnic0 | head -6"
x "ip neigh del 10.9.0.50 dev vnic0"
rm -f /tmp/arp.txt
