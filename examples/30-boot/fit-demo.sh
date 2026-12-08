#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# fit-demo.sh - U-Boot images built with mkimage (u-boot-tools):
#   1. a legacy uImage (64-byte header in front of the kernel),
#   2. a FIT image built by "mkimage -f auto" from files,
#   3. a FIT image from an explicit .its, with hashes and an RSA signature,
#      verified the way U-Boot does it (fit_check_sign, if available).
# The device tree compiler is the kernel's own scripts/dtc/dtc.
#
#   sh fit-demo.sh WORKDIR KERNEL INITRAMFS
set -eu
here=$(cd "$(dirname "$0")" && pwd)
w=$1; kernel=$2; initrd=$3
KDIR=${KDIR:-/opt/linux}
say() { printf '$ %s\n' "$*"; }
mkdir -p "$w"
cp "$here/fit/board.dts" "$here/fit/fit.its" "$w/"
cp "$kernel" "$w/bzImage"; cp "$initrd" "$w/initramfs.img"
cd "$w"
export PATH="$KDIR/scripts/dtc:$PATH"      # mkimage runs "dtc" for .its files

say dtc -I dts -O dtb -o board.dtb board.dts
dtc -I dts -O dtb -o board.dtb board.dts
say dtc -I dtb -O dts board.dtb '| head -n 12'
dtc -I dtb -O dts board.dtb | head -n 12
say "od -A d -t x1 -N 40 board.dtb   # FDT header: magic d00dfeed, totalsize, offsets..."
od -A d -t x1 -N 40 board.dtb | head -n 3

echo
say mkimage -A x86_64 -O linux -T kernel -C none -a 0x1000000 -e 0x1000000 \
    -n "Linux 7.3.8" -d bzImage uImage
mkimage -A x86_64 -O linux -T kernel -C none -a 0x1000000 -e 0x1000000 \
    -n "Linux 7.3.8" -d bzImage uImage
say "od -A x -t x1 -N 64 uImage   # the legacy 64-byte header"
od -A x -t x1 -N 64 uImage

echo
say mkimage -f auto -A x86_64 -O linux -T kernel -C none -a 0x1000000 \
    -e 0x1000000 -n "Linux 7.3.8" -d bzImage -b board.dtb -i initramfs.img auto.itb
mkimage -f auto -A x86_64 -O linux -T kernel -C none -a 0x1000000 \
    -e 0x1000000 -n "Linux 7.3.8" -d bzImage -b board.dtb -i initramfs.img auto.itb

echo
mkdir -p keys
say openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:2048 -out keys/dev.key
openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:2048 -out keys/dev.key 2>/dev/null
say openssl req -batch -new -x509 -key keys/dev.key -subj /CN=dev -out keys/dev.crt
openssl req -batch -new -x509 -key keys/dev.key -subj /CN=dev -out keys/dev.crt
# the public key is written into a "U-Boot control DTB" (here a stub one)
printf '/dts-v1/;\n/ { };\n' > u-boot.dts
dtc -I dts -O dtb -o u-boot.dtb u-boot.dts
say mkimage -f fit.its -k keys -K u-boot.dtb -r signed.itb
mkimage -f fit.its -k keys -K u-boot.dtb -r signed.itb
say "dtc -I dtb -O dts u-boot.dtb | grep -E 'signature|key-name|required|algo'"
dtc -I dtb -O dts u-boot.dtb 2>/dev/null | grep -E 'signature|key-name|required|algo' || true
if command -v fit_check_sign >/dev/null; then
    say fit_check_sign -f signed.itb -k u-boot.dtb
    fit_check_sign -f signed.itb -k u-boot.dtb
else
    echo "(fit_check_sign is not packaged in this image: U-Boot does the same"
    echo " check at boot with the key embedded in its own control DTB)"
fi
say ls -l uImage auto.itb signed.itb
ls -l uImage auto.itb signed.itb | awk '{ printf "  %-12s %9d bytes\n", $NF, $5 }'
