#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# arch-list.sh - list the CPU architectures of a kernel tree (arch/*) with a
# few properties read from their Kconfig files and directories.
#
#   sh arch-list.sh [KSRC]        (default: /opt/linux)
#
# Columns (evidence found in the Kconfig files of arch/<a>/, not a vendor
# support claim):
#   64BIT   "config 64BIT" (or an always-64-bit "def_bool y") exists
#   !MMU    the MMU can be disabled (a "config MMU" with a prompt), i.e. uClinux
#           style no-MMU kernels are possible
#   RUST    the architecture selects HAVE_RUST
#   EFI     the architecture offers "config EFI"
#   DT      the architecture selects OF / USE_OF (device tree)
#   defconfigs / .dts: number of arch/<a>/configs/* and arch/<a>/boot/dts/**.dts
set -eu
src=${1:-/opt/linux}
cd "$src/arch"
printf '%-11s %-5s %-5s %-5s %-4s %-4s %10s %6s\n' ARCH 64BIT !MMU RUST EFI DT \
    defconfigs .dts
n=0
for a in */; do
    a=${a%/}
    [ -f "$a/Kconfig" ] || continue   # arch/x86_64 etc. are build-time links
    k=$(mktemp)
    find "$a" -name 'Kconfig*' -exec cat {} + > "$k"     # arch/sh/mm/Kconfig etc.
    yn() { if grep -Eq "$1" "$k"; then echo yes; else echo -; fi; }
    b64=$(yn '^config 64BIT')
    # a "config MMU" followed within 3 lines by a 'bool "..."' prompt
    nommu=$(awk '/^config MMU$/ { f = 4 } f && /^[[:space:]]+bool[[:space:]]+"/ { y = 1 }
                 f { f-- } END { print (y ? "yes" : "-") }' "$k")
    rust=$(yn 'select HAVE_RUST')
    efi=$(yn '^config EFI$')
    dt=$(yn 'select (OF|USE_OF)([[:space:]]|$)')
    ndef=$(ls "$a/configs" 2>/dev/null | wc -l)
    ndts=$(find "$a/boot/dts" -name '*.dts' 2>/dev/null | wc -l)
    printf '%-11s %-5s %-5s %-5s %-4s %-4s %10d %6d\n' "$a" "$b64" "$nommu" "$rust" \
        "$efi" "$dt" "$ndef" "$ndts"
    rm -f "$k"
    n=$((n + 1))
done
echo "$n architecture directories."
