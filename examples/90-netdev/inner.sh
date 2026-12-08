#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# inner.sh - runs inside the lab VM (lab/vm.sh): network drivers, sk_buff,
# packet paths, copies and latency. Called by run.sh.
set -u
E=/work/examples/90-netdev
S=$E/scripts
U=$E/user
cd "$E"
x() { echo "\$ $*"; sh -c "$*" 2>&1; rc=$?; [ $rc -eq 0 ] || echo "[exit status $rc]"; }
sec() { printf '\n======== %s ========\n' "$*"; }
dmesg -C
: > /tmp/klog
mount | grep -q ' /sys/kernel/tracing ' || mount -t tracefs nodev /sys/kernel/tracing

sec "N1. vnic: load, registration events, the devices in the root netns"
x insmod netnotify/netnotify.ko
x insmod vnic/vnic.ko
x "ip -d link show vnic0"
x "ethtool -i vnic0"
x "ethtool -k vnic0 | grep -E '^(scatter|tx-checksumming|tcp-segm|generic-segm|generic-rec|rx-check)'"
x "ls /sys/class/net/vnic0/queues/ /sys/class/net/vnic0/queues/tx-0/byte_queue_limits"
x "cat /sys/class/net/vnic0/threaded /sys/class/net/vnic0/napi_defer_hard_irqs /sys/class/net/vnic0/gro_flush_timeout"

sec "N2. two namespaces over vnic: ping, statistics"
x sh $S/topo.sh up vnic
x "dmesg | grep netnotify"
x "ip netns exec ns1 ping -c 3 10.9.0.2"
x "ip netns exec ns1 ethtool vnic0 | grep -E 'Speed|Duplex|Link detected'"
x "ip -n ns1 -s link show vnic0"
x "ip netns exec ns2 ethtool -S vnic1"
x "ip netns exec ns1 ip -s -s neigh show dev vnic0"

sec "N3. the TX and RX paths of one ping"
x sh $S/path-trace.sh 10.9.0.2

sec "N4. /proc/net/dev and softnet_stat, and their deltas during a transfer"
x "ip netns exec ns2 iperf3 -s -1 -D -p 5303; sleep 0.5"
x sh $S/netstat-decode.sh -d ip netns exec ns1 iperf3 -c 10.9.0.2 -p 5303 -t 2
x "ip netns exec ns1 sh $S/netstat-decode.sh | grep -E 'vnic|lo |cpu|^[0-9]'"
x "ip netns exec ns1 cat /sys/class/net/vnic0/queues/tx-0/byte_queue_limits/limit"
x "ip netns exec ns2 ethtool -S vnic1"

sec "N5. throughput over vnic"
x sh $S/iperf3-measure.sh vnic

sec "N6. per-layer latency of a 1024-byte message (vnic)"
x sh $S/latency.sh $U 2000 udp
x sh $S/topo.sh down
echo "--- the same with the simulated RX interrupt 200 us after the frame"
x rmmod vnic
x insmod vnic/vnic.ko irq_delay_us=200
x sh $S/topo.sh up vnic
x "sh $S/latency.sh $U 2000 'udp tcp'"
x sh $S/topo.sh down

sec "N7. flow control: small ring, small budget, UDP flood"
x rmmod vnic
x insmod vnic/vnic.ko ring_size=8 irq_delay_us=500 napi_weight=4
x sh $S/topo.sh up vnic
x "ip netns exec ns2 iperf3 -s -1 -D -p 5304; sleep 0.5"
x "ip netns exec ns1 iperf3 -c 10.9.0.2 -p 5304 -u -b 0 -l 1400 -t 2 | grep -E 'sender|receiver'"
x "ip netns exec ns1 ethtool -S vnic0; ip netns exec ns2 ethtool -S vnic1"
BQL=/sys/class/net/vnic0/queues/tx-0/byte_queue_limits
x "ip netns exec ns1 sh -c 'cd $BQL && grep -H . limit limit_max inflight'"
x "ip netns exec ns1 tc -s qdisc show dev vnic0 | head -3"
x sh $S/topo.sh down
x rmmod vnic
x insmod vnic/vnic.ko

sec "N8. a hand-built UDP frame: skbtx + tcpdump + socat"
x sh $S/topo.sh up vnic-root
MAC=$(ip netns exec ns2 cat /sys/class/net/vnic1/address)
ip netns exec ns2 tcpdump -l -n -e -vv -i vnic1 -c 3 udp port 5555 > /tmp/td.txt 2>&1 &
ip netns exec ns2 timeout 5 socat -u UDP-RECV:5555 - > /tmp/socat.txt &
sleep 1.5
x insmod skbtx/skbtx.ko ifname=vnic0 saddr=10.9.0.1 daddr=10.9.0.2 dmac=$MAC dport=5555 count=3
x rmmod skbtx
wait
echo "\$ ip netns exec ns2 tcpdump -n -e -vv -i vnic1 -c 3 udp port 5555"
cat /tmp/td.txt
echo "\$ ip netns exec ns2 socat -u UDP-RECV:5555 -"
cat /tmp/socat.txt; echo
x "dmesg | grep skbtx"

sec "N9. ARP: packet_type handlers (arptap) and the neighbour table"
x insmod arptap/arptap.ko ifname=vnic0
x sh $S/neigh.sh $U
x rmmod arptap
x "dmesg | grep arptap"

sec "N10. drop reasons"
x sh $S/dropwatch.sh $E
x sh $S/topo.sh down

sec "N11. veth and loopback: throughput, copies, zero copy"
x sh $S/topo.sh up veth
x "ip netns exec ns1 ethtool -i veth0 | head -2"
x sh $S/iperf3-measure.sh veth
x sh $S/copy-trace.sh $U
x sh $S/topo.sh down
x sh $S/iperf3-measure.sh lo

sec "N12. in-tree virtual drivers: dummy, veth, netdevsim"
x modprobe dummy numdummies=0
x "ip link add d0 type dummy && ip link set d0 up"
x modprobe netdevsim
x "echo '1 1' > /sys/bus/netdevsim/new_device; sleep 0.5"
x "ip -br link show | grep -vE '^lo '"
x "ip link add v0 type veth peer name v1 && ip link set v0 up && ip link set v1 up"
x "ip link set vnic0 up"
x sh $S/drvcompare.sh lo d0 v0 vnic0 $(ls /sys/bus/netdevsim/devices/netdevsim1/net/)
x "ip link del v0; ip link set vnic0 down"
x "echo 1 > /sys/bus/netdevsim/del_device"
x "ip link del d0"
x "rmmod netdevsim dummy"

sec "N13. sk_buff API walk-through (skbdemo)"
dmesg >> /tmp/klog; dmesg -C
x insmod skbdemo/skbdemo.ko
x rmmod skbdemo
x "dmesg | grep 'skbdemo: ' | sed 's/^.*skbdemo: //'"

sec "N14. unregistration events, then on-demand loading with netdev-* aliases"
x rmmod vnic
x "dmesg | grep netnotify | tail -12"
x sh $S/modload.sh $E/vnic/vnic.ko $U
x rmmod netnotify

sec "N15. kernel log check"
dmesg >> /tmp/klog
x "grep -ciE 'warning|bug:|lockdep|kasan|refcount_t|leak|call trace' /tmp/klog || true"
