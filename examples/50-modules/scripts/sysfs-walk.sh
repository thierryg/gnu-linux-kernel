#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# sysfs-walk.sh - show where one device lives in the device model: its
# kobject path, bus, driver, module, modalias, uevent, attributes, and the
# symlinks that the bus and the driver keep pointing to it.
#
#   sysfs-walk.sh /sys/bus/platform/devices/kdt-sensor.0
set -eu
d=$(readlink -f "${1:?usage: sysfs-walk.sh SYSFS_DEVICE_PATH}")
echo "kobject path : $d"
echo "subsystem    : $(basename "$(readlink -f "$d/subsystem")")"
if [ -e "$d/driver" ]; then
	drv=$(readlink -f "$d/driver")
	echo "driver       : $drv"
	[ -e "$drv/module" ] && echo "module       : $(basename "$(readlink -f "$drv/module")")"
else
	echo "driver       : (none bound)"
fi
[ -r "$d/modalias" ] && echo "modalias     : $(cat "$d/modalias")"
echo "uevent       :"
sed 's/^/    /' "$d/uevent"
echo "attributes   :"
for a in "$d"/*; do
	[ -f "$a" ] || continue
	n=$(basename "$a")
	case $n in uevent|modalias|driver_override) continue ;; esac
	perm=$(stat -c %A "$a")
	if [ -r "$a" ] && [ "${perm#*r}" != "$perm" ]; then
		printf '    %-12s %s  %s\n' "$n" "$perm" "$(head -c 60 "$a" 2>/dev/null | head -1)"
	else
		printf '    %-12s %s\n' "$n" "$perm"
	fi
done
b=$(basename "$d")
echo "links to it  :"
find /sys/bus /sys/class -maxdepth 4 -name "$b" 2>/dev/null | sed 's/^/    /'
exit 0
