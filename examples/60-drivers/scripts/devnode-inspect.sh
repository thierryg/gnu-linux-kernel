#!/bin/sh
# devnode-inspect.sh - from a /dev node to the kernel objects behind it:
# type and major:minor (stat), the driver name registered for that major
# (/proc/devices), the sysfs device (/sys/dev/{char,block}/MAJ:MIN), its
# subsystem, the bound driver and the module that provides it.
#
#   devnode-inspect.sh /dev/null /dev/ring0 ...
# SPDX-License-Identifier: BSD-3-Clause
set -eu

major_name() { # $1 = c|b, $2 = major
	sect=Character; [ "$1" = b ] && sect=Block
	awk -v s="$sect" -v m="$2" '/^[A-Z]/ { in_s = ($1 == s) }
		in_s && $1 == m { print $2; exit }' /proc/devices
}

printf '%-18s %-4s %-8s %-10s %-10s %-12s %s\n' \
	NODE TYPE MAJ:MIN MAJOR-NAME SUBSYSTEM DRIVER SYSFS-PATH
for node in "$@"; do
	if [ -c "$node" ]; then t=c; dir=char
	elif [ -b "$node" ]; then t=b; dir=block
	else echo "$node: not a device node" >&2; continue; fi
	mm=$(stat -L -c '%Hr:%Lr' "$node")
	name=$(major_name "$t" "${mm%%:*}")
	sys=/sys/dev/$dir/$mm
	if [ -e "$sys" ]; then
		path=$(readlink -f "$sys")
		subsys=$(basename "$(readlink -f "$path/subsystem")")
		drv=-
		[ -e "$path/device/driver" ] &&
			drv=$(basename "$(readlink -f "$path/device/driver")")
		[ -e "$path/driver" ] && drv=$(basename "$(readlink -f "$path/driver")")
		path=${path#/sys}
	else
		path="(no sysfs entry)"; subsys=-; drv=-
	fi
	printf '%-18s %-4s %-8s %-10s %-10s %-12s %s\n' \
		"$node" "$t" "$mm" "${name:--}" "$subsys" "$drv" "$path"
done
