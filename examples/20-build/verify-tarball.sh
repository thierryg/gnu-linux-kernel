#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# verify-tarball.sh VERSION DESTDIR - download a kernel release from
# cdn.kernel.org, authenticate it the two ways kernel.org supports, extract it.
#  1. sha256sums.asc: checksums of every file, signed by the kernel.org
#     checksum autosigner key -> check the signature, then the checksum.
#  2. linux-X.Y.Z.tar.sign: the developer's signature (Linus for mainline,
#     Greg Kroah-Hartman for stable) of the *uncompressed* tar.
# Keys are fetched with WKD (Web Key Directory, https://kernel.org/...) from
# their kernel.org e-mail addresses: no key server needed.
set -eu
ver=$1 dest=$2
major=${ver%%.*}
url=https://cdn.kernel.org/pub/linux/kernel/v$major.x
dl=$dest/dl
mkdir -p "$dl"
GNUPGHOME=$dl/gnupg; export GNUPGHOME
mkdir -p "$GNUPGHOME"; chmod 700 "$GNUPGHOME"
cd "$dl"

echo "$ curl -O $url/{linux-$ver.tar.xz,linux-$ver.tar.sign,sha256sums.asc}"
for f in "linux-$ver.tar.xz" "linux-$ver.tar.sign" sha256sums.asc; do
	curl -fsSLO "$url/$f"
done
ls -l "linux-$ver.tar.xz" "linux-$ver.tar.sign" sha256sums.asc | awk '{print $5, $9}'

echo "$ gpg2 --locate-keys torvalds@kernel.org gregkh@kernel.org autosigner@kernel.org"
gpg --batch --locate-keys torvalds@kernel.org gregkh@kernel.org \
	autosigner@kernel.org 2>&1 | grep -E '^gpg: key|^ +[0-9A-F]{40}$|^uid|^pub'

echo "$ gpg2 --verify sha256sums.asc"
gpg --batch --verify sha256sums.asc 2>&1
echo "$ grep ' linux-$ver.tar.xz\$' sha256sums.asc | sha256sum -c -"
grep " linux-$ver.tar.xz\$" sha256sums.asc | sha256sum -c -

echo "$ xz -cd linux-$ver.tar.xz | gpg2 --verify linux-$ver.tar.sign -"
xz -cd "linux-$ver.tar.xz" | gpg --batch --verify "linux-$ver.tar.sign" - 2>&1

# Negative test: one modified byte in the middle of the tar stream.
echo "$ xz -cd linux-$ver.tar.xz | (modify byte 1000000) | gpg2 --verify ..."
xz -cd "linux-$ver.tar.xz" |
	python3 -c 'import sys
d = bytearray(sys.stdin.buffer.read()); d[1000000] ^= 1
sys.stdout.buffer.write(d)' |
	gpg --batch --verify "linux-$ver.tar.sign" - 2>&1 | grep -E 'BAD|Good' || true

echo "$ tar xf linux-$ver.tar.xz -C $dest"
tar xf "linux-$ver.tar.xz" -C "$dest"
du -sh "$dest/linux-$ver" | awk '{print $1, "extracted"}'
