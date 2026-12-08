#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# pkg-formats-demo.sh EXDIR SRCTREE TINYOBJ KVER WORKDIR - package the SAME
# module (dkms/kdemo_dkms-1.0) in the formats whose tools exist in the lab
# (.deb with dh_dkms, .rpm for DKMS and as a prebuilt kmod), then the
# kernel's own packaging targets other than bindeb-pkg/tar-pkg
# (install-demo.sh): binrpm-pkg, targz/tarzst-pkg, dir-pkg, pacman-pkg.
# The recipes of packaging/ for other distributions are listed, not built.
set -eu
ex=$1 src=$2 o=$3 kver=$4 w=$5
pkg=$ex/dkms/kdemo_dkms-1.0
rm -rf "$w"; mkdir -p "$w"

echo "=== .deb (debhelper + dh_dkms)"
sh "$ex/deb-dkms-demo.sh" "$pkg" "$ex/dkms/debian" "$w/deb"

echo "=== .rpm (rpmbuild)"
if ! command -v rpmbuild >/dev/null; then
	echo "(installing rpm: not in the lab image)"
	apt-get update -qq >/dev/null 2>&1 &&
	DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends \
		rpm >/dev/null 2>&1 || true
fi
if command -v rpmbuild >/dev/null; then
	top=$w/rpm
	mkdir -p "$top/SOURCES"
	tar czf "$top/SOURCES/kdemo_dkms-1.0.tar.gz" -C "$(dirname "$pkg")" kdemo_dkms-1.0
	for spec in kdemo_dkms-dkms.spec kmod-kdemo_dkms.spec; do
		echo "$ rpmbuild -bb --define '_topdir rpm' --define 'kver $kver' $spec"
		rpmbuild -bb --define "_topdir $top" --define "kver $kver" \
			"$ex/packaging/rpm/$spec" > "$w/rpmbuild.log" 2>&1 ||
			{ tail -n 15 "$w/rpmbuild.log"; continue; }
		grep '^Wrote:' "$w/rpmbuild.log" | sed "s|$top/||"
	done
	echo "$ rpmbuild -bs --define '_topdir rpm' kdemo_dkms-dkms.spec"
	rpmbuild -bs --define "_topdir $top" "$ex/packaging/rpm/kdemo_dkms-dkms.spec" \
		2>&1 | grep '^Wrote:' | sed "s|$top/||"
	for r in "$top"/RPMS/*/*.rpm; do
		echo "$ rpm -qip $(basename "$r") | grep -E \
'Name|Version|Release|Architecture|Summary'"
		rpm -qip "$r" 2>/dev/null | grep -E \
			'^(Name|Version|Release|Architecture|Summary) *:'
		echo "$ rpm -qlp $(basename "$r")"
		rpm -qlp "$r" 2>/dev/null
		echo "$ rpm -qp --requires --scripts $(basename "$r") | grep -v rpmlib"
		rpm -qp --requires "$r" 2>/dev/null | grep -v rpmlib
		rpm -qp --scripts "$r" 2>/dev/null
	done
	echo "$ rpmspec -P kdemo_dkms-kmodtool.spec   (needs kmodtool: Fedora/RHEL only)"
	rpmspec -P "$ex/packaging/rpm/kdemo_dkms-kmodtool.spec" 2>&1 | grep -v '^ *$' | \
		head -n 4 || true
else
	echo "rpmbuild not installed: RPM examples not built"
fi

echo "=== kernel packaging targets (tiny kernel)"
cd "$src"
for t in targz-pkg tarzst-pkg dir-pkg; do
	echo "$ make O=tiny64 $t"
	make -s O="$o" "$t" >/dev/null 2>&1 || echo "$t failed"
done
ls -l "$o"/linux-*.tar.gz "$o"/linux-*.tar.zst 2>/dev/null | awk '{print $5, $9}' | \
	sed "s|$o/||"
echo "$ find tar-install -type f | sort"
(cd "$o" && find tar-install -type f | sort)
if command -v rpmbuild >/dev/null; then
	echo "$ make O=tiny64 binrpm-pkg"
	make -s O="$o" binrpm-pkg > "$w/binrpm.log" 2>&1 || tail -n 5 "$w/binrpm.log"
	for r in "$o"/rpmbuild/RPMS/*/*.rpm; do
		[ -f "$r" ] || continue
		echo "$(basename "$r"): $(rpm -qlp "$r" 2>/dev/null | wc -l) files"
		rpm -qlp "$r" 2>/dev/null | grep -E \
			'^/boot/|modules\.dep$|^/usr/src/kernels/[^/]*$' | head -n 6
	done
fi
echo "$ make O=tiny64 pacman-pkg"
make -s O="$o" pacman-pkg 2>&1 | grep -v __sub-make | tail -n 3 || true

echo "=== recipes for other systems (not built here)"
(cd "$ex/packaging" && find . -type f | sort | sed 's|^\./||')
