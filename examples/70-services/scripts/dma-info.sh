#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# dma-info.sh - what the DMA layer looks like on this machine: IOMMU groups,
# swiotlb, DMA zones, a PCI device's DMA-related sysfs, dmaengine channels,
# and for ATA disks the transfer mode libata negotiated (what "hdparm -d"
# used to show for IDE in 2010).
#
#   dma-info.sh [PCI_BDF]
set -eu
echo "== IOMMU"
n=$(ls /sys/kernel/iommu_groups 2>/dev/null | wc -l)
[ "$n" -eq 0 ] && n="0 (no IOMMU: DMA addresses are physical addresses)"
echo "iommu groups: $n"
echo "== swiotlb"
t=/sys/kernel/debug/swiotlb
if [ -r $t/io_tlb_nslabs ]; then
    echo "bounce pool: $(cat $t/io_tlb_nslabs) slabs of 2 KiB," \
         "$(cat $t/io_tlb_used) in use"
else
    echo "no bounce pool ($t is empty): x86 sets one up only with RAM above 4 GiB,"
    echo "memory encryption, or swiotlb=force on the command line"
fi
echo "== zones usable for DMA (free pages)"
awk '/^Node/ && ($4 == "DMA" || $4 == "DMA32" || $4 == "Normal") { z = $4 }
     z && /pages free/ { print "  " z ": " $3; z = "" }' /proc/zoneinfo
if [ $# -ge 1 ]; then
    d=/sys/bus/pci/devices/$1
    echo "== $1"
    echo "driver: $(basename "$(readlink "$d/driver" 2>/dev/null || echo none)")"
    cmd=$(setpci -s "$1" COMMAND)
    echo "PCI COMMAND register 0x$cmd: bus master $(( (0x$cmd >> 2) & 1 ))"
    [ -d "$d/msi_irqs" ] && echo "msi irqs: $(ls "$d/msi_irqs" | tr '\n' ' ')"
    echo "legacy irq: $(cat "$d/irq")"
fi
echo "== dmaengine channels"
chans=$(ls /sys/class/dma 2>/dev/null | tr '\n' ' ')
echo "${chans:-(none on this machine)}"
echo "== ATA devices: transfer mode negotiated by libata"
for a in /sys/class/ata_device/*; do
    [ "$(cat "$a/class")" = none ] && continue
    echo "${a##*/}: class $(cat "$a/class"), xfer_mode $(cat "$a/xfer_mode")," \
         "dma_mode $(cat "$a/dma_mode")"
done
