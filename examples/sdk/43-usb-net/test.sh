#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# 43-usb-net/test.sh - runs in the lab VM from /work/examples/sdk.
# Bench: configfs gadget with the "ecm" function (1209:0003) on dummy_hcd.
# Gadget side: netdev usbN, moved to network namespace "gad" (10.43.0.1);
# host side: sdknet0 from the sdknet driver, renamed enx<MAC> by udev (10.43.0.2).
set -eu
. ./test-lib.sh
. ./40-usb-bulk/bench/usb-lib.sh
D=./43-usb-net
F=$CFS/net/functions/ecm.usb0
sdk_begin sdknet 'sdknet|usb_f_ecm|ecm|usb0'

sec "bench: ECM gadget function + host driver"
run usb_bench_start
run gadget_create net 0x1209 0x0003 \"SDK ECM adapter\"
run gadget_function net ecm.usb0
run echo 02:00:00:00:43:01 \> $F/dev_addr
run echo 02:00:00:00:43:02 \> $F/host_addr
run gadget_link net ecm.usb0
run insmod $D/sdknet.ko dyndbg=+p
run gadget_bind net
check "device enumerated" usb_wait 1209 0003
U=$(usb_find 1209 0003 || echo none)
check "net_device registered" wait_for /sys/bus/usb/devices/$U:1.0/net
sleep 0.5
# udev (systemd-udevd runs in the VM) renames sdknet0 to a predictable name
N=$(ls /sys/bus/usb/devices/$U:1.0/net | head -1)
run ls /sys/bus/usb/devices/$U:1.0/net
run sh ./40-usb-bulk/bench/usb-tree.sh
G=$(cat $F/ifname)
run cat $F/ifname
run readlink /sys/class/net/$N/device

sec "link up on both sides (gadget netdev in its own namespace)"
run ip netns add gad
run ip link set $G netns gad
run ip -n gad addr add 10.43.0.1/24 dev $G
run ip -n gad link set $G up
run ip addr add 10.43.0.2/24 dev $N
run ip link set $N up
sleep 1
run ip -br link show $N
run ip -n gad -br link show $G
run ethtool -i $N \| head -3
run "ethtool $N | grep -E 'Speed|Duplex|Link detected'"
check "carrier on" [ "$(cat /sys/class/net/$N/carrier)" = 1 ]

sec "traffic"
run ping -c 3 -i 0.2 -W 2 10.43.0.1
run ip netns exec gad iperf3 -s -1 -D
sleep 0.5
run "iperf3 -c 10.43.0.1 -t 2 -f m | grep -E 'sender|receiver' | sed 's/^\[ *[0-9]*\]//'"
run ip -s link show $N
run ip link set $N promisc on
sleep 0.3
run ip link set $N promisc off

sec "down/up (URBs killed and resubmitted, altsetting 0/1)"
run ip link set $N down
run ip link set $N up
sleep 1
run ping -c 2 -i 0.2 -W 2 10.43.0.1

sec "unplug while up"
ping -i 0.05 -c 200 -W 1 10.43.0.1 > /dev/null 2>&1 &
P=$!
sleep 0.5
run gadget_unbind net
wait $P || true
sleep 0.3
check "netdev gone" [ ! -e /sys/class/net/$N ]
run ip netns del gad
run gadget_remove net
run rmmod sdknet
sdk_end
