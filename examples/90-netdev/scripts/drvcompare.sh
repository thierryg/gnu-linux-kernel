#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# drvcompare.sh - compare virtual network drivers side by side: driver
#                 name, queues, default qdisc, and a few feature flags.
#
#   drvcompare.sh DEV...
set -eu
printf "%-9s %-10s %4s %4s %-11s %-9s %-9s %-9s\n" dev driver txq rxq qdisc \
	tx-csum tso gro
for d in "$@"; do
	drv=$(ethtool -i "$d" 2>/dev/null | sed -n 's/^driver: //p')
	txq=$(ls -d /sys/class/net/"$d"/queues/tx-* | wc -l)
	rxq=$(ls -d /sys/class/net/"$d"/queues/rx-* 2>/dev/null | wc -l)
	q=$(ip link show "$d" | sed -n 's/.* qdisc \([^ ]*\).*/\1/p')
	feat() { ethtool -k "$d" | sed -n "s/^[[:space:]]*$1: \([a-z]*\).*/\1/p"; }
	printf "%-9s %-10s %4s %4s %-11s %-9s %-9s %-9s\n" "$d" "${drv:--}" "$txq" "$rxq" \
		"$q" "$(feat tx-checksumming)" "$(feat tcp-segmentation-offload)" \
		"$(feat generic-receive-offload)"
done
