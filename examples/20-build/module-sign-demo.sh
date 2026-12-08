#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# module-sign-demo.sh SRCTREE MODULE BZIMAGE WORKDIR - sign a module by hand the way
# the kernel build does (scripts/sign-file + a key generated from an x509
# template like certs/default_x509.genkey), inspect the appended signature,
# and sign a bzImage for UEFI Secure Boot with sbsign.
set -eu
src=$1 mod=$2 bz=$3 w=$4
rm -rf "$w"; mkdir -p "$w"; cd "$w"
cat > x509.genkey <<'EOT'
[ req ]
default_bits = 4096
distinguished_name = req_distinguished_name
prompt = no
string_mask = utf8only
x509_extensions = myexts

[ req_distinguished_name ]
O = KDT lab
CN = KDT lab module signing key

[ myexts ]
basicConstraints=critical,CA:FALSE
keyUsage=digitalSignature
subjectKeyIdentifier=hash
authorityKeyIdentifier=keyid
EOT
echo "$ openssl req -new -nodes -utf8 -sha512 -days 3650 -batch -x509 -config \
x509.genkey -outform PEM -out signing_key.pem -keyout signing_key.pem"
openssl req -new -nodes -utf8 -sha512 -days 3650 -batch -x509 -config x509.genkey \
	-outform PEM -out signing_key.pem -keyout signing_key.pem 2>/dev/null
openssl x509 -in signing_key.pem -outform DER -out signing_key.x509
openssl x509 -in signing_key.pem -noout -subject -fingerprint -sha1

# scripts/sign-file is a host program built only when CONFIG_MODULE_SIG=y;
# the lab kernel has no module signing, so build it from its source.
# Same flags as scripts/Makefile: ssl-common.h is in scripts/, and
# <linux/module_signature.h> comes from tools/include/uapi (UAPI since 7.1).
echo "$ gcc -I scripts -I tools/include/uapi -o sign-file scripts/sign-file.c -lcrypto"
gcc -O2 -I"$src/scripts" -I"$src/tools/include/uapi" -o sign-file \
	"$src/scripts/sign-file.c" -lcrypto 2>&1 | grep -v deprecated || true
cp "$mod" m.ko
strip --strip-debug m.ko
ls -l m.ko | awk '{print $5, "bytes before signing"}'
echo "$ ./sign-file sha512 signing_key.pem signing_key.x509 m.ko"
./sign-file sha512 signing_key.pem signing_key.x509 m.ko
ls -l m.ko | awk '{print $5, "bytes after signing"}'
echo "$ tail -c 28 m.ko | od -c | head -n 2"
tail -c 28 m.ko | od -c | head -n 2
echo "$ modinfo -F signer -F sig_key -F sig_hashalgo -F sig_id m.ko"
for f in sig_id signer sig_key sig_hashalgo; do printf '%-13s ' "$f:"; modinfo -F \
	"$f" ./m.ko; done
echo "$ scripts/extract-module-sig.pl -s m.ko > m.sig; openssl pkcs7 -inform DER -in \
m.sig -print | grep -E 'algorithm|issuer'"
perl "$src/scripts/extract-module-sig.pl" -s m.ko > m.sig 2>/dev/null
openssl pkcs7 -inform DER -in m.sig -noout -print 2>/dev/null |
	grep -E 'algorithm:|issuer:' | sed 's/^ *//' | sort -u
echo "$ ./sign-file sha1 signing_key.pem signing_key.x509 m.ko   (7.0 removed SHA-1 \
support in the kernel)"
cp "$mod" m1.ko; ./sign-file sha1 signing_key.pem signing_key.x509 m1.ko 2>&1 || true
grep -E '^config MODULE_SIG_SHA' "$src/kernel/module/Kconfig" | tr '\n' ' '; echo

# UEFI Secure Boot: the kernel image itself is a PE/COFF binary, signed
# with Authenticode (sbsign) and verified by shim/firmware.
cp "$bz" bzImage
echo "$ sbsign --key signing_key.pem --cert signing_key.pem --output bzImage.signed \
bzImage"
sbsign --key signing_key.pem --cert signing_key.pem --output bzImage.signed bzImage 2>&1
echo "$ sbverify --cert signing_key.pem bzImage.signed"
sbverify --cert signing_key.pem bzImage.signed 2>&1
echo "$ sbverify --list bzImage.signed | head -n 4"
sbverify --list bzImage.signed 2>&1 | head -n 4
