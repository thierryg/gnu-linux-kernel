#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# patchflow.sh - the life of a kernel patch, without network: a developer
# commits a fix with the usual trailers (Signed-off-by, Fixes, Assisted-by...),
# formats it as an e-mail, checks it with checkpatch.pl, and a maintainer
# applies it with "git am -s", extending the Signed-off-by chain.
#
#   sh patchflow.sh [KSRC]      (default: /opt/linux, for scripts/checkpatch.pl)
set -eu
ksrc=${1:-/opt/linux}
w=$(mktemp -d)
trap 'rm -rf "$w"' EXIT
export GIT_CONFIG_GLOBAL="$w/gitconfig" GIT_PAGER=cat
git config --global init.defaultBranch master
git config --global user.name "Jane Developer"
git config --global user.email jane@example.invalid
# fixed dates, so that the commit ids printed below are reproducible
export GIT_AUTHOR_DATE="2026-12-01T10:00:00+0000" GIT_COMMITTER_DATE="2026-12-01T10:00:00+0000"

say() { printf '$ %s\n' "$*"; }
cd "$w"
git init -q dev && cd dev
mkdir -p drivers/misc
cat > drivers/misc/demo.c <<'C'
// SPDX-License-Identifier: GPL-2.0
#include <linux/module.h>
#include <linux/slab.h>

static char *buf;

static int __init demo_init(void)
{
	buf = kmalloc(64, GFP_KERNEL);
	return 0;
}

static void __exit demo_exit(void)
{
	kfree(buf);
}

module_init(demo_init);
module_exit(demo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("demo");
C
git add . && git commit -q -s -m "misc: demo: add demo driver"
bad=$(git rev-parse --short=12 HEAD)

# the fix: check the allocation (the bug was "found" by a tool, say it)
sed -i 's/\tbuf = kmalloc(64, GFP_KERNEL);/\tbuf = kmalloc(64, GFP_KERNEL);\n\tif (!buf)\n\t\treturn -ENOMEM;/' \
    drivers/misc/demo.c
git commit -q -a -s -F - \
  --trailer "Fixes: $bad (\"misc: demo: add demo driver\")" \
  --trailer "Reported-by: Some Tester <tester@example.invalid>" \
  --trailer "Assisted-by: LLM coccinelle" <<'M'
misc: demo: check the kmalloc() return value

demo_init() stores the result of kmalloc() without checking it, so an
allocation failure is only detected by the first user of the buffer.
Return -ENOMEM instead, as the driver cannot work without it.
M
say git log -1 --format=fuller
git log -1 --format=fuller
echo
say git interpret-trailers --parse '<' commit message
git log -1 --format=%B | git interpret-trailers --parse
echo
say git format-patch -1 --subject-prefix='PATCH v2' -o out/
git format-patch -q -1 --subject-prefix='PATCH v2' -o out/
ls out/
echo
say cat out/0001-*.patch
cat out/0001-*.patch
echo
say scripts/checkpatch.pl --no-tree out/0001-*.patch
perl "$ksrc/scripts/checkpatch.pl" --no-tree out/0001-*.patch || true
echo
# the maintainer applies it to his tree, adding his own Signed-off-by
cd "$w"
git clone -q dev maint && cd maint
git reset -q --hard HEAD~1
git config user.name "Max Maintainer"; git config user.email max@example.invalid
say git am -s ../dev/out/0001-*.patch
git am -s ../dev/out/0001-*.patch
say git log -1 --format='%an (author) / %cn (committer)%n%n%(trailers)'
git log -1 --format='%an (author) / %cn (committer)%n%n%(trailers)'
