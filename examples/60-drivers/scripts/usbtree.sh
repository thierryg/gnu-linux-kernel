#!/bin/sh
# usbtree.sh - USB devices and interfaces from /sys/bus/usb/devices:
# devices are named BUS-PORT[.PORT...] (root hubs: usbN), interfaces
# DEVICE:CONFIG.INTERFACE. Shows IDs, speed, class and the bound driver.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
cd /sys/bus/usb/devices
for d in *; do
	case $d in *:*) continue ;; esac
	printf '%-8s %s:%s %6s Mbps class %s "%s"%s\n' "$d" \
		"$(cat "$d/idVendor")" "$(cat "$d/idProduct")" "$(cat "$d/speed")" \
		"$(cat "$d/bDeviceClass")" "$(cat "$d/product" 2>/dev/null || echo ?)" \
		"$( [ -e "$d/driver" ] && echo " driver=$(basename "$(readlink "$d/driver")")")"
	for i in "$d":*; do
		[ -e "$i/bInterfaceClass" ] || continue
		printf '  %-12s class %s/%s/%s, %s endpoints, driver=%s\n' "$i" \
			"$(cat "$i/bInterfaceClass")" "$(cat "$i/bInterfaceSubClass")" \
			"$(cat "$i/bInterfaceProtocol")" "$(cat "$i/bNumEndpoints")" \
			"$( [ -e "$i/driver" ] && basename "$(readlink "$i/driver")" || echo none)"
	done
done
