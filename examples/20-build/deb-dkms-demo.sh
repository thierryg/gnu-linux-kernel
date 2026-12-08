#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# deb-dkms-demo.sh PKGDIR DEBIANDIR WORKDIR - build a Debian "-dkms"
# package of the DKMS example with debhelper's dh_dkms (dh-sequence-dkms),
# then look at what it contains and what its postinst does. It is not
# installed (dkms-demo.sh already did the equivalent by hand).
set -eu
pkg=$1 deb=$2 w=$3
if ! command -v dh_dkms >/dev/null; then
	echo "$ apt-get install debhelper dh-dkms"
	apt-get update -qq >/dev/null 2>&1 &&
	DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends \
		debhelper dh-dkms >/dev/null 2>&1 || { echo "dh-dkms not installable"; exit 0; }
fi
rm -rf "$w"; mkdir -p "$w/kdemo-dkms-1.0"
cp "$pkg"/* "$w/kdemo-dkms-1.0/"
cp -r "$deb" "$w/kdemo-dkms-1.0/debian"
cd "$w/kdemo-dkms-1.0"
echo "$ dpkg-buildpackage -b -us -uc -d   (-d: build-essential is not installed)"
dpkg-buildpackage -b -us -uc -d >../build.log 2>&1 || { tail -n 20 ../build.log; exit 1; }
grep -E 'dh_dkms|building package' ../build.log | sed 's/^ *//'
cd ..
echo "$ dpkg-deb -c kdemo-dkms_1.0-1_all.deb"
dpkg-deb -c kdemo-dkms_1.0-1_all.deb | awk '{print $6}'
echo "$ dpkg-deb -f kdemo-dkms_1.0-1_all.deb Depends"
dpkg-deb -f kdemo-dkms_1.0-1_all.deb Depends
echo "$ dpkg-deb -e kdemo-dkms_1.0-1_all.deb ctl && grep -v '^#' ctl/postinst"
dpkg-deb -e kdemo-dkms_1.0-1_all.deb ctl
grep -v -E '^#|^$' ctl/postinst
echo "$ grep -v '^#' ctl/prerm"
grep -v -E '^#|^$' ctl/prerm
