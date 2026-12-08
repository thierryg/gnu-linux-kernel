#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# usb-tree.sh - print the USB device tree from sysfs: for every device its
# VID:PID, speed, product string and runtime-PM state, and for every
# interface its class, endpoints and bound driver. A "why is my driver not
# bound?" tool: compare the interface class/IDs with the driver's id_table.
set -eu
for d in /sys/bus/usb/devices/*; do
	[ -f "$d/idVendor" ] || continue
	n=$(basename "$d")
	printf '%-6s %s:%s %4s Mb/s  %-26s pm=%s/%s\n' "$n" \
		"$(cat "$d/idVendor")" "$(cat "$d/idProduct")" "$(cat "$d/speed")" \
		"$(cat "$d/product" 2>/dev/null || echo '?')" \
		"$(cat "$d/power/control")" "$(cat "$d/power/runtime_status")"
	for i in "$d"/"$n":*; do
		[ -f "$i/bInterfaceClass" ] || continue
		drv=-
		[ -e "$i/driver" ] && drv=$(basename "$(readlink "$i/driver")")
		eps=$(cd "$i" && ls -d ep_* 2>/dev/null | tr '\n' ' ')
		printf '  %-12s class %s/%s/%s  %s driver=%s\n' "$(basename "$i")" \
			"$(cat "$i/bInterfaceClass")" "$(cat "$i/bInterfaceSubClass")" \
			"$(cat "$i/bInterfaceProtocol")" "$eps" "$drv"
	done
done
