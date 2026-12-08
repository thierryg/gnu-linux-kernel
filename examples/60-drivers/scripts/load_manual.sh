#!/bin/sh
# load_manual.sh - the KDT2010 slide-267 loader, for drivers that do NOT
# create their device node: load the module, look its dynamic major up in
# /proc/devices, mknod the node by hand. Kept for history and for minimal
# systems without devtmpfs; a driver that calls device_create() (or a
# misc/tty/usb class helper) does not need it.
#
#   load_manual.sh MODULE.ko NAME NODE
# SPDX-License-Identifier: BSD-3-Clause
set -eu
ko=$1; name=$2; node=$3

insmod "$ko"
major=$(awk -v n="$name" '$2 == n { print $1; exit }' /proc/devices)
[ -n "$major" ] || { echo "no major for $name" >&2; exit 1; }
rm -f "$node"
mknod -m 0666 "$node" c "$major" 0
ls -l "$node"
