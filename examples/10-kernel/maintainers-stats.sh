#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# maintainers-stats.sh - what the MAINTAINERS file says about the organisation
# of the project, and who to send a patch to (scripts/get_maintainer.pl).
#
#   sh maintainers-stats.sh [KSRC]        (default: /opt/linux)
#
# Personal e-mail addresses printed by get_maintainer.pl are masked; public
# mailing lists are kept.
set -eu
src=${1:-/opt/linux}
m=$src/MAINTAINERS
# An entry is a title line followed by "X:\t" field lines; count entries that
# have at least one field after the start of the real list ("3C59X NETWORK...").
start=$(grep -n '^Maintainers List' "$m" | cut -d: -f1)
tail -n +"$start" "$m" > /tmp/maint.$$
entries=$(awk '/^[A-Z0-9].*[^:]$/ && prev == "" { t = 1 } /^[A-Z]:\t/ && t { n++; t = 0 }
               { prev = $0 } END { print n }' /tmp/maint.$$)
echo "MAINTAINERS: $(wc -l < "$m") lines, $entries entries (subsystems, drivers, files)"
echo
echo "Fields:"
for f in M R L S T F X N K W Q B C P; do
    printf '  %s: %6d\n' "$f" "$(grep -c "^$f:	" /tmp/maint.$$ || true)"
done
echo
echo "Status (S:) of the entries:"
sed -n 's/^S:\t\(.*\)/\1/p' /tmp/maint.$$ | sed 's/ *(.*)//; s/Odd fixes/Odd Fixes/' \
    | sort | uniq -c | sort -rn | awk '{ n = $1; $1 = ""; printf "  %5d %s\n", n, substr($0, 2) }'
echo
echo "Source code management (T:) of the entries:"
sed -n 's/^T:\t\([a-z]*\) .*/\1/p' /tmp/maint.$$ | sort | uniq -c | sort -rn \
    | awk '{ printf "  %5d %s\n", $1, $2 }'
echo "  git trees hosted on git.kernel.org: \
$(grep -c '^T:	git .*git\.kernel\.org' /tmp/maint.$$ || true)"
echo
echo "Most referenced mailing lists (L:):"
sed -n 's/^L:\t\([^ ]*\).*/\1/p' /tmp/maint.$$ | sort | uniq -c | sort -rn | head -10 \
    | awk '{ printf "  %5d %s\n", $1, $2 }'
rm -f /tmp/maint.$$
echo
cd "$src"
for f in drivers/net/dummy.c kernel/module/main.c init/main.c; do
    echo "\$ scripts/get_maintainer.pl --nogit --nogit-fallback --roles $f"
    perl scripts/get_maintainer.pl --nogit --nogit-fallback --roles -f "$f" 2>&1 \
        | sed -E 's/^([^<@]*)<[^>]*>/\1<address masked>/; s/^[^ ]+@[^ ]+ \((maintainer|reviewer|supporter)/<address masked> (\1/'
    echo
done
