#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# spdx-survey.sh - which licenses does the kernel source tree use?
# Counts the SPDX-License-Identifier tags of the source files (first 5 lines,
# where license-rules.rst requires the tag), and the UAPI headers that carry
# the Linux-syscall-note exception.
#
#   sh spdx-survey.sh [KSRC]        (default: /opt/linux)
set -eu
src=${1:-/opt/linux}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$src"
git init -q "$tmp/g"
git --git-dir="$tmp/g/.git" --work-tree=. ls-files -o --exclude-standard \
    | grep -E '\.(c|h|S|rs|dts|dtsi|sh|py|rst|yaml)$|(^|/)(Kconfig|Makefile|Kbuild)[^/]*$' \
    > "$tmp/files"
# one pass: "<file>\t<expression>" for the first tag found in the first 5 lines
grep -v '^$' "$tmp/files" | while IFS= read -r f; do [ -h "$f" ] || echo "$f"; done \
    > "$tmp/regular"
tr '\n' '\0' < "$tmp/regular" | xargs -0 awk '
    FNR <= 5 && !seen[FILENAME] && /SPDX-License-Identifier:/ {
        t = $0; sub(/.*SPDX-License-Identifier:[ \t]*/, "", t)
        sub(/[ \t]*\*\/.*$/, "", t); sub(/[ \t]*-->.*$/, "", t); sub(/[ \t]+$/, "", t)
        seen[FILENAME] = 1; print FILENAME "\t" t
    }' > "$tmp/tagged"
cut -f1 "$tmp/tagged" | LC_ALL=C sort > "$tmp/t1"
LC_ALL=C sort "$tmp/regular" | LC_ALL=C comm -23 - "$tmp/t1" | sed 's/$/\t(none)/' \
    > "$tmp/untagged"
cat "$tmp/tagged" "$tmp/untagged" > "$tmp/tags"

total=$(wc -l < "$tmp/tags")
none=$(awk -F'\t' '$2 == "(none)"' "$tmp/tags" | wc -l)
echo "Files examined: $total   without an SPDX tag in their first 5 lines: $none"
echo
echo "Most frequent SPDX-License-Identifier expressions:"
cut -f2 "$tmp/tags" | grep -v '^(none)$' | sort | uniq -c | sort -rn | head -15 \
    | awk '{ n = $1; $1 = ""; printf "  %7d %s\n", n, substr($0, 2) }'
echo
echo "Expressions per family (each file counted once):"
cut -f2 "$tmp/tags" | grep -v '^(none)$' | awk '
    { e = $0; gsub(/[()]/, "", e); k = "other single license" }
    e ~ / OR | or |\//                          { k = "multi-licensed (... OR ...)" }
    e !~ / OR | or |\// && e ~ /^GPL-2\.0(-only)?( WITH Linux-syscall-note)?$/ {
                                               k = "GPL-2.0 only" }
    e !~ / OR | or |\// && e ~ /^GPL-2\.0(\+|-or-later)( WITH Linux-syscall-note)?$/ {
                                               k = "GPL-2.0 or later" }
    { n[k]++; if (e ~ /Linux-syscall-note/) sc++ }
    END {
        for (k in n) printf "  %-30s %7d\n", k, n[k]
        printf "  %-30s %7d\n", "(any) WITH Linux-syscall-note", sc
    }' | sort
echo
grep -E '(^|/)include/uapi/.*\.h	' "$tmp/tags" > "$tmp/uapi" || true
uapi=$(wc -l < "$tmp/uapi")
uapi_note=$(grep -c 'Linux-syscall-note' "$tmp/uapi" || true)
echo "UAPI headers (include/uapi, arch/*/include/uapi): $uapi, with Linux-syscall-note: $uapi_note"
echo "UAPI headers without the note: their licenses"
grep -v 'Linux-syscall-note' "$tmp/uapi" | cut -f2 | sort | uniq -c | sort -rn | head -8
echo "  examples:"
grep -v 'Linux-syscall-note' "$tmp/uapi" | head -4 \
    | awk -F'\t' '{ printf "  %-58s %s\n", $1, $2 }'
