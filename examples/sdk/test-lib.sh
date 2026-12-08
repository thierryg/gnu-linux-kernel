# SPDX-License-Identifier: BSD-3-Clause
# test-lib.sh - helpers sourced by every NN-name/test.sh of the SDK.
# test.sh runs INSIDE the lab VM, as root, with /work/examples/sdk as the
# current directory (run.sh starts it that way). Typical use:
#
#   #!/bin/sh
#   set -eu
#   . ./test-lib.sh
#   sdk_begin sdkplat                # name used to filter dmesg at the end
#   run insmod ./00-template-platform/sdkplat.ko
#   run cat /sys/bus/platform/devices/sdkplat.0/value
#   check "value is 42" [ "$(cat /sys/.../value)" = 42 ]
#   try cat /nonexistent              # allowed to fail; status is printed
#   run rmmod sdkplat
#   sdk_end                           # dmesg of the driver + verdict + exit
#
# Every command is printed as "$ cmd" before its output so the result files
# read like a terminal session. A failed `run` or `check` does not stop the
# script (so the module still gets unloaded); sdk_end exits 1 if anything
# failed or if the kernel log contains a warning, BUG, lockdep or KASAN report.

SDK_FAILS=0
SDK_NAME=sdk
SDK_DMESG_PAT=

# sec TITLE: section header
sec() { printf '\n======== %s ========\n' "$*"; }

# run CMD...: print and execute (eval: pipes, redirections, functions work);
# a non-zero status counts as a failure.
run() {
	printf "%s\n" "$ $*"
	rc=0
	eval "$*" 2>&1 || rc=$?
	if [ "$rc" -ne 0 ]; then
		echo "[exit status $rc] FAILED"
		SDK_FAILS=$((SDK_FAILS + 1))
	fi
	return 0
}

# try CMD...: same, but a non-zero status is expected/allowed (and printed).
try() {
	printf "%s\n" "$ $*"
	rc=0
	eval "$*" 2>&1 || rc=$?
	[ "$rc" -eq 0 ] || echo "[exit status $rc]"
	return 0
}

# expect_fail CMD...: the command MUST fail (e.g. invalid input rejected).
expect_fail() {
	printf "%s\n" "$ $*"
	rc=0
	eval "$*" 2>&1 || rc=$?
	if [ "$rc" -eq 0 ]; then
		echo "[unexpected success] FAILED"
		SDK_FAILS=$((SDK_FAILS + 1))
	else
		echo "[exit status $rc, as expected]"
	fi
	return 0
}

# check DESCRIPTION TEST...: evaluate a test silently, print ok/FAILED.
check() {
	d=$1; shift
	if eval "$*" >/dev/null 2>&1; then
		echo "check: $d: ok"
	else
		echo "check: $d: FAILED"
		SDK_FAILS=$((SDK_FAILS + 1))
	fi
	return 0
}

# fail MESSAGE: record a failure.
fail() { echo "FAILED: $*"; SDK_FAILS=$((SDK_FAILS + 1)); }

# insmod: a module that does not load (wrong vermagic, unknown symbol) must
# fail the test even when the call is not wrapped in `run`.
insmod() {
	rc=0
	command insmod "$@" || rc=$?
	[ "$rc" -eq 0 ] || fail "insmod $* (status $rc)"
	return "$rc"
}

# wait_for PATH [TENTHS]: wait until PATH exists (udev, deferred probe...).
wait_for() {
	n=${2:-50}
	while [ ! -e "$1" ] && [ "$n" -gt 0 ]; do sleep 0.1; n=$((n - 1)); done
	[ -e "$1" ]
}

# sdk_begin NAME [DMESG_REGEX]: clear the kernel log, remember the driver name.
sdk_begin() {
	SDK_NAME=$1
	SDK_DMESG_PAT=${2:-$1}
	dmesg -C
	echo "### $SDK_NAME: test on $(uname -r), $(nproc) CPU(s)"
}

# sdk_end: print the driver's kernel messages, scan the whole log for kernel
# warnings, print the verdict line parsed by run.sh, exit 0/1.
sdk_end() {
	sec "kernel log (dmesg | grep -E '$SDK_DMESG_PAT')"
	dmesg | grep -E "$SDK_DMESG_PAT" || echo "(no message)"
	bad=$(dmesg | grep -E 'WARNING:|BUG:|Oops|KASAN|UBSAN|possible circular|possible recursive|inconsistent lock|refcount_t:|list_(add|del) corruption|INFO: task|kmemleak|general protection|version magic|disagrees about version|Unknown symbol' || true)
	if [ -n "$bad" ]; then
		echo "kernel reported problems:"
		echo "$bad"
		SDK_FAILS=$((SDK_FAILS + 1))
	fi
	if [ "$SDK_FAILS" -eq 0 ]; then
		echo "SDK-RESULT: PASS $SDK_NAME"
		exit 0
	fi
	echo "SDK-RESULT: FAIL $SDK_NAME ($SDK_FAILS failure(s))"
	exit 1
}
