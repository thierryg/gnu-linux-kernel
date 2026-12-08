#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# mkinitramfs.sh - build a minimal busybox initramfs:
#   OUT/early.cpio   uncompressed archive built by the kernel's gen_init_cpio
#   OUT/main.cpio.gz busybox + /init, built with cpio -H newc and gzip
#   OUT/initramfs.img = early.cpio + main.cpio.gz (the kernel unpacks
#                       concatenated archives, compressed or not, one by one)
#
#   sh mkinitramfs.sh OUTDIR
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=$1
KDIR=${KDIR:-/opt/linux}
rm -rf "$out/root"
mkdir -p "$out/root/bin" "$out/root/sbin" "$out/root/proc" "$out/root/sys" \
         "$out/root/dev" "$out/root/etc" "$out/root/tmp"
cp /bin/busybox "$out/root/bin/busybox"          # busybox-static: no libraries
for app in sh mount umount cat echo env sort grep head cut uname dmesg \
           poweroff ls sed tr awk sleep; do
    ln -s busybox "$out/root/bin/$app"
done
cp "$here/init.sh" "$out/root/init"
cp "$here/cmdline-decode.sh" "$out/root/bin/cmdline-decode.sh"
chmod 0755 "$out/root/init"
# the early archive: gen_init_cpio resolves file locations from its cwd
echo "this file comes from the first, uncompressed, cpio archive" > "$out/early-marker.txt"
(cd "$out" && "$KDIR/usr/gen_init_cpio" "$here/early.list") > "$out/early.cpio"
(cd "$out/root" && find . | LC_ALL=C sort | cpio -o -H newc -R 0:0 --quiet) \
    | gzip -9 -n > "$out/main.cpio.gz"
cat "$out/early.cpio" "$out/main.cpio.gz" > "$out/initramfs.img"
ls -l "$out/early.cpio" "$out/main.cpio.gz" "$out/initramfs.img" \
    | awk '{ printf "  %-40s %8d bytes\n", $NF, $5 }'
