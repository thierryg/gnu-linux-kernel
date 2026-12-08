#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# dkms-cleanup.sh NAME VERSION KVER - uninstall for one kernel, then remove
# the module version from every kernel and from the DKMS tree.
set -eu
name=$1 ver=$2 k=$3
run() { echo "$ $*"; "$@"; }
run dkms uninstall -m "$name" -v "$ver" -k "$k"
run dkms status
run dkms remove -m "$name" -v "$ver" --all
run dkms status
echo "$ ls /var/lib/dkms; ls /lib/modules/$k/updates 2>&1"
ls /var/lib/dkms; ls "/lib/modules/$k/updates" 2>&1 || true
rm -rf "/usr/src/$name-$ver"
