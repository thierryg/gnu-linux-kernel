#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# run.sh - build and test the drivers of the Driver Development Kit (Part XII)
# in the lab image: each driver is built in the container (W=1, warnings are
# reported), then tested in its own freshly booted lab VM (lab/vm.sh) with the
# driver's qemu.opts / cmdline. One result file per driver:
# results/sdk-NN-name.txt, and a summary table at the end.
#
#   sh examples/sdk/run.sh [-k] [-t] [-o DIR] [DRIVER...]
#     DRIVER   10-uart or uart (default: every NN-name/ directory)
#     -k       use the KASAN kernel (/opt/linux-kasan; Rust drivers are skipped);
#              results go to results/kasan/ unless -o is given
#     -t       write a tar of the result files to stdout (logs go to stderr), to
#              get them out of a `docker run --rm -i` container:
#
#   cd R && tar c lab examples/sdk | docker run --rm -i --device /dev/kvm \
#       -e VM_CPUS=2 -e VM_MEM=1G lab/kernel:7.3 \
#       sh -c 'tar x && sh examples/sdk/run.sh -t 10-uart 20-pci-edu' | tar x
set -eu
R=$(cd "$(dirname "$0")/../.." && pwd)
SDK=$R/examples/sdk
OUT=$R/results
KASAN=0
TAR=0
OUT_SET=0
while getopts kto: opt; do
	case $opt in
	k) KASAN=1 ;;
	t) TAR=1 ;;
	o) OUT=$OPTARG; OUT_SET=1 ;;
	*) sed -n '2,20s/^# \{0,1\}//p' "$0" >&2; exit 2 ;;
	esac
done
shift $((OPTIND - 1))
[ "$TAR" = 1 ] && exec 3>&1 1>&2
if [ "$KASAN" = 1 ]; then
	KDIR=/opt/linux-kasan
	# Keep the reference results: KASAN results go to results/kasan/.
	[ "$OUT_SET" = 1 ] || OUT=$R/results/kasan
else
	KDIR=${KDIR:-/opt/linux}
fi
export KDIR
mkdir -p "$OUT"

# Resolve the driver list (directory names, or names without the number).
dirs=
if [ $# -eq 0 ]; then
	for d in "$SDK"/[0-9][0-9]-*/; do d=${d%/}; set -- "$@" "${d##*/}"; done
fi
for a in "$@"; do
	a=${a%/}
	d=$(cd "$SDK" && ls -d "$a" [0-9][0-9]-"$a" 2>/dev/null | head -1 || true)
	if [ -z "$d" ] || [ ! -f "$SDK/$d/Makefile" ]; then
		echo "run.sh: unknown driver '$a'" >&2; exit 2
	fi
	dirs="$dirs $d"
done

summary=
status=0
for d in $dirs; do
	res=$OUT/sdk-$d.txt
	echo "== $d" >&2
	t0=$(date +%s)
	verdict=PASS
	if [ "$KASAN" = 1 ] && ls "$SDK/$d"/*.rs >/dev/null 2>&1; then
		echo "SKIP: Rust driver, the KASAN kernel has no Rust support" > "$res"
		summary="$summary$d SKIP 0
"
		echo "   SKIP (Rust driver, no Rust in the KASAN kernel)" >&2
		continue
	fi
	{
		echo "### $d: build against $(make -s -C "$KDIR" kernelversion) ($KDIR), W=1"
		echo "\$ make -C examples/sdk/$d KDIR=$KDIR"
		# Clean first: the .ko files of a previous build may come from the
		# other tree (KASAN or not) and would not load (vermagic mismatch).
		make -s -C "$SDK/$d" KDIR="$KDIR" clean >/dev/null 2>&1 || true
		make -s -C "$SDK/$d" KDIR="$KDIR" 2>&1
	} > "$res.build" 2>&1 || verdict=FAIL-BUILD
	# The build log goes into the result file; any compiler warning is a failure.
	cat "$res.build" > "$res"
	if grep -qE 'warning:|error:' "$res.build"; then
		[ "$verdict" = PASS ] && verdict=FAIL-WARN
	fi
	rm -f "$res.build"
	(cd "$SDK/$d" && ls -1 *.ko 2>/dev/null | while read -r k; do
		echo "built: $d/$k ($(stat -c %s "$k") bytes)"; done) >> "$res"
	if [ "$verdict" = PASS ]; then
		# One VM by default (qemu.opts + cmdline); a "vms" file lists several
		# boots, one per line: NAME;QEMU OPTIONS;KERNEL PARAMETERS. test.sh
		# sees the boot's name in $SDK_VM.
		if [ -s "$SDK/$d/vms" ]; then
			grep -v '^#' "$SDK/$d/vms" > /tmp/sdk-vms.$$
		else
			q=; a=
			[ -s "$SDK/$d/qemu.opts" ] && q=$(cat "$SDK/$d/qemu.opts")
			[ -s "$SDK/$d/cmdline" ] && a=$(cat "$SDK/$d/cmdline")
			echo "default;$q;$a" > /tmp/sdk-vms.$$
		fi
		while IFS=';' read -r vm qopts kargs; do
			[ -n "$vm" ] || continue
			{
				echo
				echo "### $d: test in the VM ($vm)"
				echo "\$ lab/vm.sh -q \"$qopts\" -a \"$kargs\" sh $d/test.sh"
			} >> "$res"
			rc=0
			n0=$(grep -c '^SDK-RESULT: PASS' "$res" || true)
			# QEMU (virtme-ng) reopens /proc/self/fd/1 and fd/2 with O_TRUNC:
			# give it a pipe, never a file, and get the status through a file.
			{ r=0; (cd "$R" && timeout "${SDK_TIMEOUT:-300}" lab/vm.sh -q "$qopts" \
				-a "$kargs" "cd $SDK && SDK_VM=$vm sh $d/test.sh") < /dev/null || r=$?
			  echo $r > "$res.rc"; } 2>&1 | cat >> "$res"
			rc=$(cat "$res.rc"); rm -f "$res.rc"
			n1=$(grep -c '^SDK-RESULT: PASS' "$res" || true)
			if [ "$rc" -ne 0 ] || [ "$n1" -le "$n0" ]; then
				verdict=FAIL-TEST
			fi
		done < /tmp/sdk-vms.$$
		rm -f /tmp/sdk-vms.$$
	fi
	t1=$(date +%s)
	summary="$summary$d $verdict $((t1 - t0))
"
	case $verdict in PASS) ;; *) status=1 ;; esac
	echo "   $verdict ($((t1 - t0)) s, $res)" >&2
done

echo
echo "### SDK summary (kernel $(make -s -C "$KDIR" kernelversion), KASAN=$KASAN)"
printf '%-24s %-11s %s\n' DRIVER RESULT TIME
printf '%s' "$summary" | while read -r d v t; do
	printf '%-24s %-11s %ss\n' "$d" "$v" "$t"
done
if [ "$TAR" = 1 ]; then
	# Paths in the archive are relative to the repository root when OUT is
	# inside it (results/..., results/kasan/...), so "| tar x" there works.
	case $OUT in
	"$R"/*) base=$R; rel=${OUT#"$R"/} ;;
	*) base=$(dirname "$OUT"); rel=$(basename "$OUT") ;;
	esac
	(cd "$base" && for d in $dirs; do echo "$rel/sdk-$d.txt"; done | tar c -T -) >&3
fi
exit $status
