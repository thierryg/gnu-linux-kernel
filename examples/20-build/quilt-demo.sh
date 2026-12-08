#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# quilt-demo.sh SRCTREE KDEMODIR - manage two patches on a pristine kernel
# tree with quilt: 0001 changes EXTRAVERSION in the top Makefile, 0002 adds
# the kdemo driver (drivers/misc/kdemo). Then the plain patch(1) operations
# of the original course: --dry-run, -R, and a rejected hunk (.rej).
set -eu
src=$1 kdemo=$2
cd "$src"
export QUILT_PATCHES=patches
run() { echo "$ $*"; "$@"; }

run quilt new 0001-Makefile-set-EXTRAVERSION.patch
run quilt add Makefile
echo "$ sed -i 's/^EXTRAVERSION =\$/EXTRAVERSION = -kdt/' Makefile"
sed -i 's/^EXTRAVERSION =$/EXTRAVERSION = -kdt/' Makefile
run quilt refresh -p ab --no-timestamps --no-index
run cat patches/0001-Makefile-set-EXTRAVERSION.patch

run quilt new 0002-misc-add-kdemo-driver.patch
run quilt add drivers/misc/Kconfig drivers/misc/Makefile
for f in Kconfig Makefile kdemo.h kdemo_main.c kdemo_stats.c; do
	quilt add "drivers/misc/kdemo/$f" >/dev/null
done
mkdir -p drivers/misc/kdemo
cp "$kdemo"/Kconfig "$kdemo"/Makefile "$kdemo"/*.[ch] drivers/misc/kdemo/
# Hook the new directory into the parent Kconfig menu and Makefile.
sed -i 's|^source "drivers/misc/issei/Kconfig"$|&\nsource "drivers/misc/kdemo/Kconfig"|' \
	drivers/misc/Kconfig
printf 'obj-$(CONFIG_KDEMO)\t\t+= kdemo/\n' >> drivers/misc/Makefile
run quilt refresh -p ab --no-timestamps --no-index
echo "$ quilt diff -p ab -P 0002-misc-add-kdemo-driver.patch | grep -E '^(\+\+\+|@@)'"
quilt diff -p ab -P 0002-misc-add-kdemo-driver.patch | grep -E '^(\+\+\+|@@)'
run quilt series -v
run quilt files
echo "$ quilt pop -a && grep '^EXTRAVERSION' Makefile"
quilt pop -a; grep '^EXTRAVERSION' Makefile
echo "$ quilt push -a && grep '^EXTRAVERSION' Makefile"
quilt push -a; grep '^EXTRAVERSION' Makefile
ls .pc

# patch(1): test the reverse application without touching anything.
p1=$src/patches/0001-Makefile-set-EXTRAVERSION.patch
run patch -p1 -R --dry-run -i "$p1"
# -p0 keeps the a/ prefix, so the file is not found.
echo "$ patch -p0 --dry-run -f -i $p1"
patch -p0 --dry-run -f -i "$p1" || echo "exit status $?"

# Applying 0001 where the context changed (fuzz), then where the removed
# line itself changed (reject, .rej file).
t=$(mktemp -d)
mkdir -p "$t/a" "$t/b"
sed -e '1a # a line added by someone else' -e 's/^EXTRAVERSION = -kdt$/EXTRAVERSION =/' \
	-e 's/^# \*DOCUMENTATION\*$/# *DOC*/' Makefile > "$t/a/Makefile"
sed -e 's/^EXTRAVERSION = -kdt$/EXTRAVERSION = -rc1/' Makefile > "$t/b/Makefile"
cd "$t/a"
echo "$ (one line added above, last context line changed) patch -p1 -i \
0001-Makefile-set-EXTRAVERSION.patch"
patch -p1 -i "$p1"
cd "$t/b"
echo "$ (EXTRAVERSION = -rc1 in the target) patch -p1 -i \
0001-Makefile-set-EXTRAVERSION.patch"
patch -p1 -i "$p1" || echo "exit status $?"
echo "$ find . -name '*.rej' -o -name '*.orig'"
find . -name '*.rej' -o -name '*.orig'
run cat Makefile.rej
rm -rf "$t"
