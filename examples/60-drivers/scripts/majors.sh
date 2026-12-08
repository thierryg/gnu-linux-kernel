#!/bin/sh
# majors.sh - character/block majors in use (/proc/devices) and the free
# character majors below 255, i.e. what register_chrdev(0, ...) chooses from
# (fs/char_dev.c scans 254..234, then 511..384, for dynamic majors).
# SPDX-License-Identifier: BSD-3-Clause
set -eu

echo "Character majors in use: $(awk '/^Character/{c=1;next} /^Block/{c=0}
	c && NF==2 {printf "%s ", $1}' /proc/devices | wc -w)"
echo "Block majors in use:     $(awk '/^Block/{b=1;next} b && NF==2 {n++}
	END {print n}' /proc/devices)"

used=$(awk '/^Character/{c=1;next} /^Block/{c=0} c && NF==2 {print $1}' \
	/proc/devices | sort -un)
printf 'Free dynamic-range char majors (234-254): '
for m in $(seq 254 -1 234); do
	echo "$used" | grep -qx "$m" || printf '%s ' "$m"
done
echo
printf 'Dynamic majors handed out (char, >= 234): '
awk '/^Character/{c=1;next} /^Block/{c=0} c && NF==2 && $1 >= 234 {
	printf "%s=%s ", $1, $2 }' /proc/devices
echo
