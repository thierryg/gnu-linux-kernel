#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# git-demo.sh WORKDIR - the git side of getting kernel sources, without
# cloning 5 GB: list the stable tags of the 7.3 branch on kernel.org, then
# show "git describe" and "git bisect run" on a small synthetic history.
set -eu
w=$1
stable=https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git
echo "$ git ls-remote --tags $stable 'v7.3*' | grep -v '\^{}'"
git ls-remote --tags "$stable" 'v7.3*' | grep -v '\^{}' | awk \
	'{print substr($1,1,12), $2}'

rm -rf "$w"; mkdir -p "$w"; cd "$w"
export GIT_AUTHOR_NAME=Lab GIT_AUTHOR_EMAIL=lab@example.invalid
export GIT_COMMITTER_NAME=Lab GIT_COMMITTER_EMAIL=lab@example.invalid
export GIT_AUTHOR_DATE='2026-12-01T12:00:00Z' GIT_COMMITTER_DATE='2026-12-01T12:00:00Z'
git init -q -b master .
# 16 commits; commit 11 introduces a "regression" (value becomes negative).
i=1
while [ $i -le 16 ]; do
	v=$i; [ $i -ge 11 ] && v=-$i
	echo "int value = $v;" > value.c
	git add value.c
	git commit -q -m "value: step $i"
	[ $i = 8 ] && git tag -a v1.0 -m "release 1.0"
	i=$((i + 1))
done
echo "$ git describe"
git describe
echo "$ git worktree add ../wt-v1.0 v1.0 && cat ../wt-v1.0/value.c"
git worktree add -q ../wt-v1.0 v1.0 2>/dev/null
cat ../wt-v1.0/value.c
cat > ../test.sh <<'EOT'
#!/bin/sh
# exit 0 = good, 1 = bad (git bisect run convention)
v=$(sed 's/[^-0-9]//g' value.c)
[ "$v" -ge 0 ]
EOT
chmod +x ../test.sh
echo "$ git bisect start HEAD v1.0 && git bisect run ../test.sh"
git bisect start HEAD v1.0 >/dev/null
git bisect run ../test.sh 2>&1 | grep -E \
	'is the first bad commit|step 1[0-9]$|bisect found'
git bisect reset >/dev/null 2>&1
