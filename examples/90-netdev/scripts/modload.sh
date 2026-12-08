#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# modload.sh - on-demand loading of a network driver: an ioctl on a missing
#              interface makes the kernel run modprobe "netdev-<name>",
#              which finds the MODULE_ALIAS("netdev-vnic0") of vnic.ko.
#
#   modload.sh VNIC_KO USERPROG_DIR
set -u
KO=$1 U=$2
T=/sys/kernel/tracing
[ -d $T/events ] || mount -t tracefs nodev $T
x() { echo "\$ $*"; sh -c "$*" 2>&1; }
M=/lib/modules/$(uname -r)

mkdir -p $M/extra && cp "$KO" $M/extra/ && depmod -a
x "modinfo -F alias vnic"
x "grep netdev-vnic0 $M/modules.alias"
x "cat /proc/sys/kernel/modprobe"
x "lsmod | grep -c '^vnic' || true"
echo 1 > $T/tracing_on
echo 1 > $T/events/module/module_request/enable
echo > $T/trace
x "ip -br link show | grep -c vnic || true"
echo "--- the SIOCGIFFLAGS ioctl: dev_ioctl() -> dev_load() -> request_module()"
x "$U/ifioctl vnic0"
x "grep -o 'module_request:.*' $T/trace"
x "lsmod | grep '^vnic'"
x "rmmod vnic"
echo "--- iproute2 resolves a name with if_nametoindex(), i.e. SIOCGIFINDEX:"
echo "--- 'ip link show NAME' loads the driver too, a netlink dump does not"
echo > $T/trace
x "ip -br link show | grep -c vnic || true"
x "ip link show vnic0 | head -1"
x "grep -o 'module_request:.*' $T/trace"
echo 0 > $T/events/module/module_request/enable
rmmod vnic
rm -f $M/extra/vnic.ko && depmod -a
