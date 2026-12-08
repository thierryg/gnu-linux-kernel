#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# new-driver.sh - start a new driver from one of the SDK templates.
#
#   new-driver.sh TYPE NAME [DESTDIR]
#     TYPE     a template directory: 00-template-platform, or its short name
#              (template-platform, uart, pci-edu, i2c, ...); `new-driver.sh -l`
#              lists them
#     NAME     the new driver's name: a C identifier in lower case (mydev)
#     DESTDIR  where to create it (default: ./NAME)
#
# Every template prefixes all of its identifiers, file names, module names,
# device names and Kconfig-like macros with its module name (sdkplat,
# SDKPLAT_..., sdkuart_..., sdk_rust_pci...). The generator copies the directory
# and replaces that prefix by NAME (lower case) and NAME in upper case, in file
# contents and in file names, then builds nothing: run `make -C DESTDIR`.
# The prefix is the first `obj-m += PREFIX.o` (or PREFIX_role.o) of the
# template's Makefile.
set -eu
SDK=$(cd "$(dirname "$0")" && pwd)
if [ "${1:-}" = -l ]; then
	(cd "$SDK" && ls -d [0-9][0-9]-*/ | tr -d /); exit 0
fi
if [ $# -lt 2 ]; then
	sed -n '3,16s/^# \{0,1\}//p' "$0" >&2; exit 2
fi
type=$1; name=$2; dest=${3:-./$name}
case $name in
*[!a-z0-9_]* | [0-9_]*) echo "NAME must match [a-z][a-z0-9_]*" >&2; exit 2 ;;
esac
src=$(cd "$SDK" && ls -d "$type" [0-9][0-9]-"$type" [0-9][0-9]-*-"$type" 2>/dev/null |
	head -1 || true)
[ -n "$src" ] && [ -f "$SDK/$src/Makefile" ] || { echo "unknown template '$type'" >&2; exit 2; }
[ -e "$dest" ] && { echo "$dest already exists" >&2; exit 2; }

# The template's prefix: first obj-m stem, cut at the first '_' unless the stem
# is something like sdk_rust_pci (prefix sdk_rust_*): we keep the whole stem
# up to its last component only when the stem has no '_' at all.
stem=$(sed -n 's/^obj-m[ \t]*+\{0,1\}=[ \t]*\([A-Za-z0-9_]*\)\.o.*/\1/p' "$SDK/$src/Makefile" | head -1)
[ -n "$stem" ] || { echo "no obj-m in $src/Makefile" >&2; exit 2; }
case $stem in
sdk_*) prefix=$stem ;;           # Rust templates: sdk_rust_pci, sdk_rust_misc
*_*) prefix=${stem%%_*} ;;       # sdkspi_ctrl -> sdkspi
*) prefix=$stem ;;
esac
PREFIX=$(echo "$prefix" | tr a-z A-Z)
NAME=$(echo "$name" | tr a-z A-Z)

mkdir -p "$dest"
(cd "$SDK/$src" && find . -type f ! -name '*.o' ! -name '*.ko' ! -name '*.mod*' \
	! -name '.*.cmd' ! -name 'Module.symvers' ! -name 'modules.order' \
	! -name '*.rmeta' -print) | while read -r f; do
	case $f in ./user/*) [ -x "$SDK/$src/$f" ] && [ "${f%.*}" = "$f" ] && continue ;; esac
	nf=$(echo "$f" | sed "s/$prefix/$name/g")
	mkdir -p "$dest/$(dirname "$nf")"
	sed -e "s/$prefix/$name/g" -e "s/$PREFIX/$NAME/g" "$SDK/$src/$f" > "$dest/$nf"
	[ -x "$SDK/$src/$f" ] && chmod +x "$dest/$nf"
done
# test.sh refers to the template directory and to ./test-lib.sh (relative to
# the SDK): point it at the new directory and at the SDK's test-lib.sh.
adest=$(cd "$dest" && pwd)
if [ -f "$dest/test.sh" ]; then
	sed -i -e "s#\./$src#$adest#g" -e "s#\. \./test-lib\.sh#. $SDK/test-lib.sh#" \
		"$dest/test.sh"
fi
echo "created $dest from $src (prefix $prefix -> $name):"
(cd "$dest" && find . -type f | sort | sed 's/^\.\//  /')
echo "next: make -C $dest KDIR=\${KDIR:-/opt/linux}"
