#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# kver.sh - where the version of a kernel is written, and how to parse a
# kernel release string.
#
#   sh kver.sh [KDIR]           (default: /opt/linux)
set -eu
kdir=${1:-/opt/linux}
echo "Top Makefile of $kdir:"
sed -n 's/^\(VERSION\|PATCHLEVEL\|SUBLEVEL\|EXTRAVERSION\|NAME\) *= */  \1 = /p' \
    "$kdir/Makefile"
echo "make kernelversion -> $(make -s -C "$kdir" kernelversion)"
echo "make kernelrelease -> $(make -s -C "$kdir" kernelrelease)  (+ CONFIG_LOCALVERSION)"
echo "include/generated/utsrelease.h: $(cat "$kdir/include/generated/utsrelease.h")"
echo "include/generated/uapi/linux/version.h:"
sed 's/^/  /' "$kdir/include/generated/uapi/linux/version.h"
echo
echo "Parsing release strings (MAJOR.MINOR[.SUBLEVEL][-rcN][-LOCAL]):"
for r in 7.4-rc6 7.3.8 6.18.67 6.12.121 7.3.8-kasan 6.8.0-149-generic \
         2.6.32.27 3.0 7.4.0-rc6-next-20261204 6.19.0-rc1+; do
    echo "$r" | awk '{
        s = $0; maj = s; sub(/\..*/, "", maj); s = substr(s, length(maj) + 2)
        min = s; sub(/[^0-9].*/, "", min); s = substr(s, length(min) + 1)
        sub_ = ""; if (s ~ /^\.[0-9]/) { s = substr(s, 2); sub_ = s; sub(/[^0-9].*/, "", sub_)
                                      s = substr(s, length(sub_) + 1) }
        rc = ""; if (s ~ /-rc[0-9]+/) { rc = s; sub(/.*-rc/, "", rc); sub(/[^0-9].*/, "", rc) }
        kind = "stable/longterm point release"
        if (maj == 2 && min == 6) kind = "2.6 era (4 numbers: 2.6.X.Y)"
        else if (rc != "") kind = "mainline release candidate"
        else if (sub_ == "" || sub_ == "0") kind = "mainline release (X.Y, sublevel 0)"
        if (s ~ /next-/) kind = kind ", linux-next snapshot"
        if (s ~ /\+$/) kind = kind ", built from a modified tree (+)"
        if (s ~ /^-[0-9]/) kind = kind ", distribution suffix \"" s "\""
        else if (s ~ /-[a-z]/ && s !~ /-rc|next-/) kind = kind ", local suffix \"" s "\""
        printf "  %-26s major=%-2s minor=%-3s sublevel=%-4s rc=%-2s  %s\n",
               $0, maj, min, (sub_ == "" ? "-" : sub_), (rc == "" ? "-" : rc), kind
    }'
done
