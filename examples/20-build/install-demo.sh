#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# install-demo.sh SRCTREE TINYOBJ LABKDIR DEST - "make install",
# "make modules_install" (stripped or not), "make headers_install", and
# the packaging targets, all into DEST instead of the live system.
set -eu
src=$1 o=$2 lab=$3 d=$4
rm -rf "$d"; mkdir -p "$d/boot"
cd "$src"
echo "$ command -v installkernel || echo none"
command -v installkernel || echo none
echo "$ make O=tiny64 INSTALL_PATH=$d/boot install"
make -s O="$o" INSTALL_PATH="$d/boot" install 2>&1 | tail -n 3
ls -l "$d/boot" | awk 'NR > 1 {print $5, $9}'

echo "$ make -C $lab INSTALL_MOD_PATH=$d/mods modules_install"
make -s -C "$lab" INSTALL_MOD_PATH="$d/mods" modules_install >/dev/null
echo "$ make -C $lab INSTALL_MOD_PATH=$d/mods-strip INSTALL_MOD_STRIP=1 modules_install"
make -s -C "$lab" INSTALL_MOD_PATH="$d/mods-strip" INSTALL_MOD_STRIP=1 \
	modules_install >/dev/null
k=$(make -s -C "$lab" kernelrelease)
echo "$ du -s --apparent-size -m mods*/lib/modules/$k/kernel"
du -s --apparent-size -m "$d"/mods*/lib/modules/"$k"/kernel | sed "s|$d/||"
echo "$ find mods/lib/modules/$k -name '*.ko' | wc -l; ls mods/lib/modules/$k"
find "$d/mods/lib/modules/$k" -name '*.ko' | wc -l
ls "$d/mods/lib/modules/$k" | tr '\n' ' '; echo
echo "$ readlink mods/lib/modules/$k/build"
readlink "$d/mods/lib/modules/$k/build" || echo "(no build link)"
echo "$ grep -m 3 . mods/lib/modules/$k/modules.dep"
grep -m 3 . "$d/mods/lib/modules/$k/modules.dep"
echo "$ zstd -q -19 a copy of veth.ko && modinfo -F vermagic veth.ko.zst"
v=$(find "$d/mods-strip" -name veth.ko)
zstd -q -19 -o /tmp/veth.ko.zst "$v"
ls -l "$v" /tmp/veth.ko.zst | awk '{print $5, $9}' | sed "s|$d/||"
modinfo -F vermagic /tmp/veth.ko.zst; rm -f /tmp/veth.ko.zst

echo "$ make O=tiny64 INSTALL_HDR_PATH=$d/usr headers_install"
make -s O="$o" INSTALL_HDR_PATH="$d/usr" headers_install
find "$d/usr/include" -name '*.h' | wc -l
ls "$d/usr/include" | tr '\n' ' '; echo

echo "$ make O=tiny64 tar-pkg"
make -s O="$o" tar-pkg 2>&1 | grep -v '^.\(./\|\.config\)' | tail -n 3 || true
tar tf "$o"/linux-*-x86.tar | sort | head -n 8
if ! command -v dh_listpackages >/dev/null; then
	echo "$ apt-get install debhelper   (bindeb-pkg needs it)"
	apt-get update -qq >/dev/null 2>&1 &&
	DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends \
		debhelper >/dev/null 2>&1 || echo "debhelper not installable"
fi
echo "$ make O=tiny64 -j$(nproc) bindeb-pkg DPKG_FLAGS=-d"
make -s O="$o" -j"$(nproc)" bindeb-pkg DPKG_FLAGS=-d >/tmp/bindeb.log 2>&1 ||
	{ tail -n 5 /tmp/bindeb.log; }
grep -E 'dpkg-deb: building' /tmp/bindeb.log | sed \
	's/.*building package/building package/'
echo "$ dpkg-deb -I linux-image-*.deb | grep -E 'Package|Version|Installed-Size'"
dpkg-deb -I "$(dirname "$o")"/linux-image-*.deb | grep -E \
	'^ (Package|Version|Installed-Size):'
echo "$ dpkg-deb -c linux-image-*.deb | grep -E 'boot/|modules.dep$'"
dpkg-deb -c "$(dirname "$o")"/linux-image-*.deb | grep -E 'boot/|modules\.dep$' |
	awk '{print $3, $6}'
