#!/bin/sh
# src-stats.sh - statistics of a kernel source tree (Part IV, "code distribution").
# usage: src-stats.sh [KSRC]   (default /opt/linux)
# Only pristine files are counted: files not newer than the top Makefile,
# i.e. what came out of the release tarball, not build products.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
KSRC=${1:-/opt/linux}
cd "$KSRC"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

ver=$(awk '/^VERSION =/{v=$3} /^PATCHLEVEL =/{p=$3} /^SUBLEVEL =/{s=$3}
           END{print v"."p"."s}' Makefile)
# list of pristine files, then "lines path" for each of them
find . -type f ! -newer Makefile ! -path './.git/*' | sed 's|^\./||' | sort > "$tmp/files"
tr '\n' '\0' < "$tmp/files" | xargs -0 wc -l 2>/dev/null | grep -v ' total$' \
    | awk '{print $1, $2}' > "$tmp/lines"

echo "Linux $ver source tree: $(wc -l < "$tmp/files") files," \
     "$(awk '{s+=$1} END{print s}' "$tmp/lines") lines (all text files)"
echo
echo "== top-level directories (files, lines, % of lines) =="
awk '{n=split($2,a,"/"); d=(n>1)?a[1]"/":a[1]; f[d]++; l[d]+=$1; t+=$1}
     END{for (d in f) printf "%-16s %7d %10d %5.1f%%\n", d, f[d], l[d], 100*l[d]/t}' \
    "$tmp/lines" | sort -k3,3nr | head -25

echo
echo "== the slide-87 grouping (core, drivers, arch, net, fs, misc) =="
awk 'BEGIN{
       split("kernel mm ipc init block lib security crypto virt io_uring rust certs",
             c, " ")
       for (i in c) core[c[i]]=1 }
     {split($2,a,"/"); d=a[1]
      g = (d in core) ? "core" : (d=="drivers"||d=="sound") ? "drivers" : \
          (d=="arch") ? "arch" : (d=="net") ? "net" : (d=="fs") ? "fs" : "misc"
      if ($2 ~ /\.(c|h|S|rs)$/) {f[g]++; l[g]+=$1; tf++; tl+=$1}}
     END{for (g in f) printf "%-8s %6.1f%% of files %6.1f%% of lines\n",
                              g, 100*f[g]/tf, 100*l[g]/tl}' \
    "$tmp/lines" | sort -k5,5nr
echo "(code files only: .c .h .S .rs; core = kernel mm ipc init block lib security"
echo " crypto virt io_uring rust certs; drivers includes sound; misc = the rest)"

echo
echo "== languages =="
awk '{ext=$2; sub(/.*\//,"",ext)
      lang = ext ~ /\.[ch]$/ ? "C (.c .h)" : ext ~ /\.[sS]$/ ? "assembly (.S .s)" : \
             ext ~ /\.rs$/ ? "Rust (.rs)" : \
             ext ~ /\.dtsi?$/ ? "device tree (.dts .dtsi)" : \
             ext ~ /\.rst$/ ? "reST documentation" : \
             ext ~ /\.(yaml|json)$/ ? "YAML/JSON (bindings, specs)" : \
             ext ~ /^Kconfig/ ? "Kconfig" : \
             ext ~ /(^Makefile|^Kbuild|\.mk$)/ ? "Makefile/Kbuild" : \
             ext ~ /\.(sh|py|pl)$/ ? "scripts (sh py pl)" : "other"
      l[lang]+=$1; f[lang]++; t+=$1}
     END{for (x in l) printf "%10d lines %7d files %5.1f%%  %s\n",
                              l[x], f[x], 100*l[x]/t, x}' \
    "$tmp/lines" | sort -rn
awk '$2 ~ /\.[ch]$/ {c+=$1} $2 ~ /\.[sS]$/ {s+=$1}
     END{printf "C vs assembly: %.1f%% C, %.1f%% assembly (of C + asm lines)\n",
         100*c/(c+s), 100*s/(c+s)}' "$tmp/lines"

echo
echo "== architectures (arch/*: lines of .c .h .S .rs) =="
awk '$2 ~ /^arch\/[^/]+\// && $2 ~ /\.(c|h|S|rs)$/ {split($2,a,"/"); l[a[2]]+=$1}
     END{for (x in l) printf "%-12s %9d\n", x, l[x]}' "$tmp/lines" | sort -k2,2nr \
    | awk '{printf "%s%s", $0, (NR%3 ? "   " : "\n")} END{if (NR%3) print ""}'
echo "$(ls arch/*/Kconfig | wc -l) architectures (arch/*/Kconfig)"
