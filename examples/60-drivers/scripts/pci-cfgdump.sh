#!/bin/sh
# pci-cfgdump.sh - decode a PCI function's configuration space header from
# sysfs (/sys/bus/pci/devices/BDF/config; unprivileged readers get only the
# first 64 bytes) and walk its capability list, without lspci.
#
#   pci-cfgdump.sh 0000:00:04.0
# SPDX-License-Identifier: BSD-3-Clause
set -eu
bdf=$1
cfg=/sys/bus/pci/devices/$bdf/config
[ -r "$cfg" ] || { echo "no $cfg" >&2; exit 1; }

# little-endian reads at a byte offset
rd8()  { od -An -tx1 -j "$1" -N1 "$cfg" | tr -d ' '; }
rd16() { od -An -tx2 -j "$1" -N2 "$cfg" | tr -d ' '; }
rd32() { od -An -tx4 -j "$1" -N4 "$cfg" | tr -d ' '; }

echo "config space of $bdf: $(stat -c %s "$cfg") bytes"
echo "  vendor:device   $(rd16 0):$(rd16 2)"
echo "  command/status  0x$(rd16 4) / 0x$(rd16 6)"
cmd=$((0x$(rd16 4)))
echo "    I/O=$((cmd & 1)) MEM=$((cmd >> 1 & 1)) BusMaster=$((cmd >> 2 & 1))" \
	"INTxDisable=$((cmd >> 10 & 1))"
echo "  revision        0x$(rd8 8)"
echo "  class           0x$(rd8 11)$(rd8 10)$(rd8 9) (base/sub/prog-if)"
echo "  header type     0x$(rd8 14)"
echo "  subsystem       $(rd16 44):$(rd16 46)"
echo "  IRQ line/pin    $((0x$(rd8 60))) / $((0x$(rd8 61))) (pin 1=INTA)"
for i in 0 1 2 3 4 5; do
	bar=$(rd32 $((16 + 4 * i)))
	[ "$bar" = 00000000 ] && continue
	v=$((0x$bar))
	if [ $((v & 1)) -eq 1 ]; then
		printf '  BAR%d            0x%s I/O port base 0x%x\n' "$i" "$bar" $((v & ~3))
	else
		printf '  BAR%d            0x%s memory base 0x%x %s-bit%s\n' "$i" "$bar" \
			$((v & ~15)) "$( [ $((v >> 1 & 3)) -eq 2 ] && echo 64 || echo 32)" \
			"$( [ $((v >> 3 & 1)) -eq 1 ] && echo ', prefetchable')"
	fi
done
status=$((0x$(rd16 6)))
if [ $((status & 0x10)) -ne 0 ]; then
	ptr=$((0x$(rd8 52) & 0xfc))
	while [ "$ptr" -ne 0 ]; do
		id=$((0x$(rd8 "$ptr")))
		case $id in
		1) n="Power Management" ;; 5) n="MSI" ;; 9) n="Vendor Specific" ;;
		16) n="PCI Express" ;; 17) n="MSI-X" ;; *) n="id $id" ;;
		esac
		extra=""
		[ "$id" -eq 5 ] && extra=" control=0x$(rd16 $((ptr + 2)))"
		printf '  capability @0x%02x: %s%s\n' "$ptr" "$n" "$extra"
		ptr=$((0x$(rd8 $((ptr + 1))) & 0xfc))
	done
fi
