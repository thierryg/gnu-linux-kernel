#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# tree-stats.sh - measure a kernel source tree: files and lines per top-level
# directory, lines per language, Kconfig symbols, share of drivers/.
#
#   sh tree-stats.sh [KSRC]        (default: /opt/linux)
#
# The lab tree is also a build tree (objects, vmlinux, generated headers). The
# kernel's own .gitignore files list every generated file, so "git ls-files
# --others --exclude-standard" run on a throw-away repository whose work tree
# is KSRC lists exactly the source files (what the release tarball contains).
set -eu
src=${1:-/opt/linux}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

git init -q "$tmp/g"
git --git-dir="$tmp/g/.git" --work-tree="$src" ls-files -o --exclude-standard \
    | LC_ALL=C sort > "$tmp/all"
# keep regular files; symbolic links (dt-bindings include prefixes...) are listed apart
(cd "$src" && while IFS= read -r f; do
    if [ -h "$f" ]; then echo "$f" >&3; else echo "$f"; fi
done < "$tmp/all" > "$tmp/files" 3> "$tmp/links")

# lines FILELIST: total number of lines of the listed files (paths relative to src)
lines() { (cd "$src" && tr '\n' '\0' < "$1" | xargs -0 cat | wc -l); }

nfiles=$(wc -l < "$tmp/files")
nlines=$(lines "$tmp/files")
ver=$(make -s -C "$src" kernelversion 2>/dev/null || echo "?")
echo "Source tree: $src (version $ver)"
echo "Tree entries: $(wc -l < "$tmp/all") ($nfiles regular files, \
$(wc -l < "$tmp/links") symbolic links)"
echo "Lines in regular files: $nlines   directories: \
$(sed -n 's|/[^/]*$||p' "$tmp/files" | sort -u | wc -l)"
echo

echo "Lines per top-level directory:"
printf '  %-14s %7s %10s %6s\n' DIRECTORY FILES LINES SHARE
for d in $(sed -n 's|/.*||p' "$tmp/files" | sort -u); do
    grep "^$d/" "$tmp/files" > "$tmp/sub"
    n=$(wc -l < "$tmp/sub"); l=$(lines "$tmp/sub")
    echo "$l $d $n"
done | sort -rn | while read -r l d n; do
    printf '  %-14s %7d %10d %5.1f%%\n' "$d/" "$n" "$l" \
        "$(echo "$l $nlines" | awk '{print 100*$1/$2}')"
done
grep -v / "$tmp/files" > "$tmp/sub"
printf '  %-14s %7d %10d\n' "(top files)" "$(wc -l < "$tmp/sub")" "$(lines "$tmp/sub")"
echo

echo "Lines per kind of file:"
awk '{
    f = $0; b = f; sub(/.*\//, "", b)
    if (b ~ /^Kconfig/)                     k = "Kconfig"
    else if (b ~ /^(Makefile|Kbuild)/)      k = "Makefile/Kbuild"
    else if (f ~ /\.c$/)                    k = "C source (.c)"
    else if (f ~ /\.h$/)                    k = "C header (.h)"
    else if (f ~ /\.[sS]$/)                 k = "assembly (.S)"
    else if (f ~ /\.rs$/)                   k = "Rust (.rs)"
    else if (f ~ /\.dtsi?$/)                k = "device tree (.dts/.dtsi)"
    else if (f ~ /\.(rst|txt)$/)            k = "documentation (.rst/.txt)"
    else if (f ~ /\.yaml$/)                 k = "YAML (DT bindings, netlink)"
    else if (f ~ /\.(sh|py|pl|awk)$/)       k = "scripts (.sh/.py/.pl/.awk)"
    else                                    k = "other"
    print k "\t" f
}' "$tmp/files" > "$tmp/kinds"
cut -f1 "$tmp/kinds" | sort -u | while read -r k; do
    awk -F'\t' -v k="$k" '$1 == k { print $2 }' "$tmp/kinds" > "$tmp/sub"
    echo "$(lines "$tmp/sub")	$(wc -l < "$tmp/sub")	$k"
done | sort -rn | while IFS='	' read -r l n k; do
    printf '  %-30s %7d files %10d lines\n' "$k" "$n" "$l"
done
echo

grep -E '(^|/)Kconfig[^/]*$' "$tmp/files" > "$tmp/kconfigs"
(cd "$src" && tr '\n' '\0' < "$tmp/kconfigs" | xargs -0 cat) \
    | sed -n 's/^[[:space:]]*\(menu\)\{0,1\}config[[:space:]]\{1,\}\([A-Za-z0-9_]\{1,\}\).*/\2/p' \
    | sort -u > "$tmp/syms"
echo "Kconfig files: $(wc -l < "$tmp/kconfigs")   distinct Kconfig symbols: \
$(wc -l < "$tmp/syms")"
if [ -f "$src/.config" ]; then
    echo "This build's .config: $(grep -c '=y$' "$src/.config") built-in (=y), \
$(grep -c '=m$' "$src/.config") modules (=m), $(grep -c '^# CONFIG_.* is not set' \
"$src/.config") not set"
fi
echo

echo "Largest subdirectories of drivers/ (lines):"
grep '^drivers/' "$tmp/files" | cut -d/ -f2 | sort -u | while read -r d; do
    grep "^drivers/$d/" "$tmp/files" > "$tmp/sub" || continue
    echo "$(lines "$tmp/sub") drivers/$d/"
done | sort -rn | head -12 | awk '{ printf "  %-22s %10d\n", $2, $1 }'
echo
echo "Largest architecture directories (lines):"
grep '^arch/' "$tmp/files" | cut -d/ -f2 | sort -u | while read -r d; do
    grep "^arch/$d/" "$tmp/files" > "$tmp/sub" || continue
    echo "$(lines "$tmp/sub") arch/$d/"
done | sort -rn | head -8 | awk '{ printf "  %-22s %10d\n", $2, $1 }'
