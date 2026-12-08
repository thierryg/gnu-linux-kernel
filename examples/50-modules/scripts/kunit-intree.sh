#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# kunit-intree.sh - add the kdtdemo directory to a copy of the kernel tree
# (the "adding a directory to the kernel" recipe: Kconfig + Makefile in the
# parent), then build a User-Mode Linux kernel with KUnit and run its tests
# with tools/testing/kunit/kunit.py.
#
#   kunit-intree.sh EXAMPLES_DIR WORKDIR
set -eu
ex=$(readlink -f "${1:?usage: kunit-intree.sh EXDIR WORKDIR}")
w=${2:?usage: kunit-intree.sh EXDIR WORKDIR}
KDIR=${KDIR:-/opt/linux}
src=$w/linux

echo "\$ rsync the $KDIR sources (no build products) to $src; make mrproper"
rsync -a --exclude='*.o' --exclude='*.ko' --exclude='*.a' --exclude='.*.cmd' \
	--exclude='*.mod' --exclude='*.mod.c' --exclude='/vmlinux*' \
	--exclude='/.tmp*' "$KDIR/" "$src/"
make -s -C "$src" mrproper

echo "\$ cp -r kunit/kdtdemo drivers/misc/ ; hook it into the parent Kconfig and Makefile"
cp -r "$ex/kunit/kdtdemo" "$src/drivers/misc/"
cp "$src/drivers/misc/Kconfig" "$w/Kconfig.orig"
cp "$src/drivers/misc/Makefile" "$w/Makefile.orig"
# source the new Kconfig just before the final "endmenu"
sed -i '$ s|^endmenu$|source "drivers/misc/kdtdemo/Kconfig"\nendmenu|' "$src/drivers/misc/Kconfig"
echo 'obj-$(CONFIG_KDT_DEMO)		+= kdtdemo/' >> "$src/drivers/misc/Makefile"
cd "$src"
diff -u "$w/Kconfig.orig" drivers/misc/Kconfig | sed "s|$w/Kconfig.orig|a/drivers/misc/Kconfig|; s|^+++ drivers|+++ b/drivers|" || true
diff -u "$w/Makefile.orig" drivers/misc/Makefile | sed "s|$w/Makefile.orig|a/drivers/misc/Makefile|; s|^+++ drivers|+++ b/drivers|" || true

# UML maps its memory from a file in $TMPDIR (or /dev/shm); Docker mounts
# /dev/shm noexec, which UML refuses.
export TMPDIR=$w/umltmp
mkdir -p "$TMPDIR"
echo "\$ tools/testing/kunit/kunit.py run --kunitconfig=drivers/misc/kdtdemo"
python3 tools/testing/kunit/kunit.py run --kunitconfig=drivers/misc/kdtdemo \
	--make_options=-j8 2>&1 | sed 's/^\[[0-9:]*\] //'
echo
echo "\$ grep -E 'CONFIG_(UML|64BIT|KUNIT|KDT_DEMO)' .kunit/.config"
grep -E '^CONFIG_(UML|64BIT|KUNIT|KDT_DEMO[A-Z_]*)=' .kunit/.config
echo "\$ file .kunit/linux"
file .kunit/linux | sed "s|$src/||" | cut -c1-110
echo
echo "\$ kunit.py exec --raw_output=kunit   (the KTAP the UML kernel prints)"
python3 tools/testing/kunit/kunit.py exec --raw_output=kunit 2>&1 \
	| grep -v '^\[' | head -40
