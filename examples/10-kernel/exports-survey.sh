#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# exports-survey.sh - how many kernel symbols are exported to modules, and how
# many of them are GPL-only?
#
#   sh exports-survey.sh [KDIR]        (default: /opt/linux)
#
# 1. Module.symvers of the build: one line per symbol exported by this
#    configuration: CRC, symbol, module (vmlinux = built in), export macro, namespace.
# 2. The source tree: every EXPORT_SYMBOL*() written, whatever the configuration.
set -eu
kdir=${1:-/opt/linux}
sv=$kdir/Module.symvers
echo "Module.symvers of this build ($(wc -l < "$sv") exported symbols):"
awk -F'\t' '{ n[$4]++ } END { for (k in n) printf "  %-22s %6d\n", k, n[k] }' "$sv" | sort
echo "  of which exported by vmlinux: $(awk -F'\t' '$3 == "vmlinux"' "$sv" | wc -l)"
echo "  in a symbol namespace:        $(awk -F'\t' '$5 != ""' "$sv" | wc -l)"
echo
echo "Most used namespaces:"
awk -F'\t' '$5 != "" { print $5 }' "$sv" | sort | uniq -c | sort -rn | head -8 \
    | awk '{ printf "  %5d %s\n", $1, $2 }'
echo
echo "Some symbols and their export type:"
for s in _printk kmalloc_caches __kmalloc_noprof jiffies ktime_get \
         register_chrdev __register_chrdev platform_driver_unregister \
         __platform_driver_register usb_register_driver pci_enable_device \
         device_create class_create misc_register sock_register \
         register_netdev dev_queue_xmit request_threaded_irq; do
    awk -F'\t' -v s="$s" '$2 == s { printf "  %-28s %-18s %s\n", $2, $4, $3 }' "$sv"
done
echo
echo "EXPORT_SYMBOL* macros written in the sources (C files):"
cd "$kdir"
grep -rhoE --include='*.c' '\<EXPORT_SYMBOL(_NS)?(_GPL)?(_NS_GPL)?\(' \
    arch block crypto drivers fs init io_uring ipc kernel lib mm net security \
    sound virt 2>/dev/null | sort | uniq -c | sort -rn \
    | awk '{ printf "  %7d %s\n", $1, $2 }'
