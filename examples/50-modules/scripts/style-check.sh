#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# style-check.sh - the static checks a patch should pass before it is sent:
# checkpatch.pl on every C/Rust source of this directory, plus the slide
# code (style/style_bad.c) to show what checkpatch reports.
#
#   style-check.sh EXAMPLES_DIR      (KDIR defaults to /opt/linux)
set -u
KDIR=${KDIR:-/opt/linux}
cp=$KDIR/scripts/checkpatch.pl
dir=${1:?usage: style-check.sh DIR}
cd "$dir" || exit 1

echo "\$ checkpatch.pl --no-tree -f style/style_bad.c"
"$cp" --no-tree -f style/style_bad.c
echo
echo "\$ checkpatch.pl --no-tree -f style/style_good.c"
"$cp" --no-tree -f style/style_good.c
echo
echo "\$ checkpatch.pl --no-tree --strict -f <every module source>  (summary)"
for f in $(find . -path ./style -prune -o \( -name '*.[ch]' -o -name '*.rs' \) -print \
	   | grep -v -e '\.mod\.c$' -e sparse-demo -e '/user/' | sort); do
	res=$("$cp" --no-tree --strict --show-types -f "$f" 2>&1)
	sum=$(echo "$res" | grep '^total:')
	printf '%-42s %s\n' "$f" "${sum:-$(echo "$res" | tail -1)}"
	echo "$res" | grep -E '^(WARNING|ERROR|CHECK):' | sed 's/^/    /'
done
echo
echo "\$ command -v clang-format"
command -v clang-format || echo "(clang-format is not installed in the lab image; the kernel ships $KDIR/.clang-format: $(test -f "$KDIR/.clang-format" && echo present))"
exit 0
