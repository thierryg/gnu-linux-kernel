#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# toolchain-check.sh SRCTREE - compare the installed build tools with the
# minimum versions required by a kernel source tree (scripts/min-tool-version.sh
# and Documentation/process/changes.rst).
set -eu
src=${1:-/opt/linux}

first_version() { # print the first x.y[.z] found in the input
	grep -o '[0-9][0-9]*\.[0-9][0-9]*\(\.[0-9][0-9]*\)\?' | head -n 1
}
min_doc() { # minimal version of a program from the changes.rst table
	awk -v p="$1" \
		'index($0, p) == 1 { $0 = substr($0, length(p) + 1); print $1; exit }' \
		"$src/Documentation/process/changes.rst"
}

printf '%-10s %-10s %-10s %s\n' TOOL MINIMUM INSTALLED COMMAND
row() { # tool minimum command...
	t=$1 min=$2; shift 2
	v=$("$@" 2>&1 | first_version || true)
	printf '%-10s %-10s %-10s %s\n' "$t" "$min" "${v:-missing}" "$*"
}
row gcc      "$(sh "$src/scripts/min-tool-version.sh" gcc)"      gcc --version
row binutils "$(sh "$src/scripts/min-tool-version.sh" binutils)" ld -v
row clang    "$(SRCARCH=x86 sh "$src/scripts/min-tool-version.sh" llvm)" clang --version
row rustc    "$(SRCARCH=x86 sh "$src/scripts/min-tool-version.sh" rustc)" rustc --version
row bindgen  "$(sh "$src/scripts/min-tool-version.sh" bindgen)"  bindgen --version
row make     "$(min_doc 'GNU make')"  make --version
row bison    "$(min_doc bison)"       bison --version
row flex     "$(min_doc flex)"        flex --version
row pahole   "$(min_doc pahole)"      pahole --version
row openssl  "$(min_doc 'openssl & libcrypto')" openssl version
row kmod     "$(min_doc kmod)"        kmod -V
row python3  "$(min_doc Python)"      python3 --version
row mkimage  "$(min_doc 'mkimage (optional)')" mkimage -V
