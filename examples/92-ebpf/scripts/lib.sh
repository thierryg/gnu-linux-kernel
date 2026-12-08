# SPDX-License-Identifier: BSD-3-Clause
# lib.sh - sourced by the inner-*.sh scripts: "x CMD..." prints "$ CMD" then runs it
# through the shell (stderr merged), so the results read like a terminal session.
x() {
	echo "\$ $*"
	eval "$*" 2>&1
	return 0
}
# section title in the results file
sec() { echo; echo "==== $* ===="; }
