#!/bin/sh
# kdb-guest.sh - guest side: attach kgdboc to the second serial port
# (ttyS1, a UNIX socket on the host), then enter the debugger with SysRq-g.
# SPDX-License-Identifier: BSD-3-Clause
echo "guest: echo ttyS1 > /sys/module/kgdboc/parameters/kgdboc"
echo ttyS1 > /sys/module/kgdboc/parameters/kgdboc
echo "guest: kgdboc=$(cat /sys/module/kgdboc/parameters/kgdboc)"
sleep 2
for round in 1 2; do
	echo "guest: echo g > /proc/sysrq-trigger   (round $round)"
	echo g > /proc/sysrq-trigger
	echo "guest: running again after the debugger"
	sleep 8
done
