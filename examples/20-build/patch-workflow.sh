#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# patch-workflow.sh SRCTREE TARBALL WORKDIR - the modern way to produce a
# kernel patch: commit in git, "git format-patch", check it with
# scripts/checkpatch.pl, find its recipients with scripts/get_maintainer.pl,
# and the b4 front end (b4 prep / b4 send -o). Nothing is e-mailed.
# The repository holds only the two files the patch modifies, plus the new
# directory, to keep the demo fast; checkpatch and get_maintainer run from the
# full SRCTREE.
set -eu
src=$1 tarball=$2 w=$3
ver=$(basename "$tarball" .tar.xz); ver=${ver#linux-}
rm -rf "$w"; mkdir -p "$w/repo"; cd "$w/repo"
export GIT_AUTHOR_DATE='2026-12-08T10:00:00Z' GIT_COMMITTER_DATE='2026-12-08T10:00:00Z'
git init -q -b master .
git config user.name "Lab User"; git config user.email "lab@example.invalid"
tar xf "$tarball" --strip-components=1 \
	"linux-$ver/drivers/misc/Kconfig" "linux-$ver/drivers/misc/Makefile"
git add -A; git commit -q -m "Linux $ver"; git tag "v$ver"

# The change: same content as quilt patch 0002.
cp -r "$src/drivers/misc/kdemo" drivers/misc/
cp "$src/drivers/misc/Kconfig" "$src/drivers/misc/Makefile" drivers/misc/
git add -A
cat > ../msg <<'EOT'
misc: add kdemo, a Kconfig/Kbuild demonstration driver

kdemo prints a greeting at init time and exposes /proc/kdemo. Its
Kconfig entry uses depends on, select, imply, a choice, an int with a
range and a string, so that each construct can be observed in .config,
in the Makefile and in the C code.
EOT
echo "$ git commit -s -F msg && git format-patch -1 -o out/"
git commit -q -s -F ../msg
git format-patch -q -1 -o ../out/ --base="v$ver"
p=$(cd ../out && pwd)/$(ls ../out)
echo "$ ls out/"; ls ../out
sed -n '1,25p' "$p"
echo "..."
tail -n 6 "$p"

echo "$ scripts/checkpatch.pl --terse out/0001-*.patch"
(cd "$src" && scripts/checkpatch.pl --terse "$p") || true
echo "$ scripts/checkpatch.pl --terse --no-signoff \
../patches/0002-misc-add-kdemo-driver.patch"
(cd "$src" && scripts/checkpatch.pl --terse --no-signoff \
	patches/0002-misc-add-kdemo-driver.patch) || true
echo "$ scripts/get_maintainer.pl --no-git out/0001-*.patch  (addresses masked)"
(cd "$src" && scripts/get_maintainer.pl --no-git "$p") |
	sed 's/<[^>]*>/<address>/; s/[A-Za-z0-9._+-]*@[A-Za-z0-9.-]*/<list address>/'

# b4: same commit, managed as a series with a cover letter.
if command -v b4 >/dev/null; then
	echo "$ b4 --version"; b4 --version
	echo "$ b4 prep -n kdemo -f v$ver"
	b4 prep -n kdemo -f "v$ver" 2>&1 | grep -v '^ *$' | head -n 5
	git cherry-pick master >/dev/null
	echo "$ b4 prep --show-info | grep -E \
'series-range|start-commit|end-commit|series-subject'"
	b4 prep --show-info 2>/dev/null | grep -E \
		'^(series-range|start-commit|end-commit|series-subject)' || true
	echo "$ b4 send -o ../b4-out   (writes the e-mails instead of sending them)"
	b4 send -o ../b4-out 2>&1 | grep -v '^ *$' | head -n 8
	ls ../b4-out
fi
