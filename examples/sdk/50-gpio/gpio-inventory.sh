#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# gpio-inventory.sh - inventory of GPIO controllers and of the lines in use,
# without libgpiod: the parent device, its driver and runtime-PM state come
# from sysfs (/sys/bus/gpio/devices/gpiochipN is the gpio_device), the
# label, line count and requested lines from debugfs (/sys/kernel/debug/gpio).
set -eu
dbg=/sys/kernel/debug/gpio
printf '%-11s %-22s %-8s %-10s %s\n' CHIP "LINES, LABEL" DEVICE DRIVER PM
for c in /sys/bus/gpio/devices/gpiochip*; do
	[ -e "$c" ] || continue
	chip=$(basename "$c")
	dev=$(readlink -f "$c/..")
	drv=-
	[ -e "$dev/driver" ] && drv=$(basename "$(readlink -f "$dev/driver")")
	pm=$(cat "$dev/power/runtime_status" 2>/dev/null || echo -)
	# "gpiochip0: 8 GPIOs, parent: platform/vgpio, vgpio:"
	info=$(sed -n "s/^$chip: \([0-9]*\) GPIOs.*, \([^,]*\):\$/\1, \2/p" $dbg)
	printf '%-11s %-22s %-8s %-10s %s\n' "$chip" "${info:-?}" \
		"$(basename "$dev")" "$drv" "$pm"
done
echo "requested lines (debugfs):"
# " gpio-0   (button              |button              ) in  lo IRQ"
grep -E '^ gpio-[0-9]+ +\(' $dbg | grep -F '|' || echo " none"
