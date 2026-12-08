#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# sbsign-demo.sh - UEFI Secure Boot signing of a kernel (EFI stub) image:
# create a test key pair (the role of a MOK, Machine Owner Key, enrolled with
# mokutil, or of a db key), sign the bzImage with sbsign (Authenticode), and
# verify it with sbverify, as shim or the firmware would.
#
#   sh sbsign-demo.sh WORKDIR KERNEL
set -eu
w=$1; kernel=$2
say() { printf '$ %s\n' "$*"; }
mkdir -p "$w"; cd "$w"
cp "$kernel" bzImage
say openssl req -batch -new -x509 -newkey rsa:2048 -nodes -days 365 \
    -subj "/CN=Lab MOK/" -keyout mok.key -out mok.crt
openssl req -batch -new -x509 -newkey rsa:2048 -nodes -days 365 \
    -subj "/CN=Lab MOK/" -keyout mok.key -out mok.crt 2>/dev/null
say sbverify --list bzImage
sbverify --list bzImage 2>&1 || true
say sbsign --key mok.key --cert mok.crt --output bzImage.signed bzImage
sbsign --key mok.key --cert mok.crt --output bzImage.signed bzImage 2>&1
say sbverify --list bzImage.signed
sbverify --list bzImage.signed 2>&1
say sbverify --cert mok.crt bzImage.signed
sbverify --cert mok.crt bzImage.signed 2>&1
openssl req -batch -new -x509 -newkey rsa:2048 -nodes -days 1 \
    -subj "/CN=Other/" -keyout other.key -out other.crt 2>/dev/null
say sbverify --cert other.crt bzImage.signed "   # a key that did not sign it"
sbverify --cert other.crt bzImage.signed 2>&1 || echo "(exit status $?)"
say "openssl x509 -in mok.crt -outform DER -out mok.der   # what mokutil --import takes"
openssl x509 -in mok.crt -outform DER -out mok.der
ls -l bzImage bzImage.signed mok.der | awk '{ printf "  %-15s %9d bytes\n", $NF, $5 }'
