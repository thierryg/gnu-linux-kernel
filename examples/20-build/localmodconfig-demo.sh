#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# localmodconfig-demo.sh SRCTREE BASECONFIG LSMOD OUTDIR - trim a
# distribution-like configuration to the modules loaded on a machine
# (LSMOD = saved "lsmod" output, here from the lab VM).
set -eu
src=$1 base=$2 lsmod=$3 o=$4
rm -rf "$o"; mkdir -p "$o"; cp "$base" "$o/.config"
cd "$src"
before_m=$(grep -c '=m$' "$o/.config"); before_y=$(grep -c '=y$' "$o/.config")
echo "$ make O=$o LSMOD=lsmod.txt localmodconfig"
make -s O="$o" LSMOD="$lsmod" localmodconfig 2>&1 | grep -v '^using config' | head \
	-n 5 || true
echo "modules (=m): $before_m -> $(grep -c '=m$' "$o/.config"); built-in (=y): \
$before_y -> $(grep -c '=y$' "$o/.config")"
echo "$ grep '=m\$' .config"
grep '=m$' "$o/.config" | head -n 20
echo "$ make O=$o LSMOD=lsmod.txt LMC_KEEP=drivers/net localmodconfig"
cp "$base" "$o/.config"
make -s O="$o" LSMOD="$lsmod" LMC_KEEP=drivers/net localmodconfig >/dev/null 2>&1
echo "modules (=m) with drivers/net kept: $(grep -c '=m$' "$o/.config")"
