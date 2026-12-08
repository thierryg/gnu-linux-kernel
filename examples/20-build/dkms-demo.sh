#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# dkms-demo.sh PKGDIR KVER... - put a DKMS package in /usr/src, then
# add/build/install it for every kernel given (the lab has 7.3.8 and
# 7.3.8-kasan). "uname -r" in the container is the host kernel, so -k is
# always explicit. dkms-cleanup.sh undoes everything.
set -eu
pkg=$1; shift
name=$(sed -n 's/^PACKAGE_NAME="\(.*\)"/\1/p' "$pkg/dkms.conf")
ver=$(sed -n 's/^PACKAGE_VERSION="\(.*\)"/\1/p' "$pkg/dkms.conf")
run() { echo "$ $*"; "$@"; }
run dkms --version
for k in "$@"; do
	echo "$ readlink /lib/modules/$k/build"
	readlink "/lib/modules/$k/build" || echo "missing: dkms cannot build for $k"
done
echo "$ cp -r $(basename "$pkg") /usr/src/$name-$ver"
rm -rf "/usr/src/$name-$ver"; cp -r "$pkg" "/usr/src/$name-$ver"
run dkms add -m "$name" -v "$ver"
run dkms status
for k in "$@"; do
	run dkms build -m "$name" -v "$ver" -k "$k"
done
run dkms status
echo "$ find /var/lib/dkms/$name -maxdepth 4 | sort"
find "/var/lib/dkms/$name" -maxdepth 4 | sort
echo "$ head -n 4 /var/lib/dkms/$name/$ver/$1/x86_64/log/make.log"
head -n 4 "/var/lib/dkms/$name/$ver/$1/x86_64/log/make.log"
for k in "$@"; do
	run dkms install -m "$name" -v "$ver" -k "$k"
done
run dkms status
echo "$ modinfo -k $1 $name | grep -E 'filename|version|vermagic|parm'"
modinfo -k "$1" "$name" | grep -E '^(filename|version|vermagic|parm):'
echo "$ grep $name /lib/modules/$1/modules.dep"
grep "$name" "/lib/modules/$1/modules.dep"
