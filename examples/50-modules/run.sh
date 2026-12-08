#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# run.sh - Part V examples: build every module in the lab container (W=1,
# checkpatch), run the static checks and the KUnit suite (User-Mode Linux),
# then boot the lab kernel with virtme-ng and run vm-tests.sh inside it.
#
#   cd R && tar c lab examples/50-modules | docker run --rm -i --device /dev/kvm \
#       -e VM_CPUS=2 -e VM_MEM=1G lab/kernel:7.3 \
#       sh -c 'tar x && sh examples/50-modules/run.sh' > results/50-modules.txt 2>&1
set -eu
KDIR=${KDIR:-/opt/linux}
export KDIR
EX=$(cd "$(dirname "$0")" && pwd)
W=/tmp/p5work
mkdir -p "$W"
say() { printf '\n######## %s\n' "$*"; }
run() { echo "\$ $*"; "$@"; }

say "Toolchain"
run uname -r
echo "\$ make -s -C \$KDIR kernelversion"; make -s -C "$KDIR" kernelversion
echo "\$ gcc --version | head -1"; gcc --version | head -1
run rustc --version
run sparse --version
run kmod --version

say "Build every module with W=1 (extra warnings)"
for d in hello params usage export/provider export/consumer platform endian \
	 cleanup cmisc rust_hello rust_misc; do
	echo "\$ make -C \$KDIR M=$d W=1 modules"
	make -C "$KDIR" M="$EX/$d" W=1 modules 2>&1 \
		| sed -e "s|$EX/||g" -e '/^make\[[0-9]\]: \(Entering\|Leaving\)/d' \
		| tee "$W/build.log"
	if grep -qiE 'warning|error' "$W/build.log"; then
		echo "BUILD PROBLEM in $d"; exit 1
	fi
done

say "What the build produced (hello)"
cd "$EX/hello"
run ls hello.ko hello.mod hello.mod.c hello.o Module.symvers modules.order
echo "\$ sed -n '1,200p' hello.mod.c"; sed -n '1,200p' hello.mod.c
run modinfo hello.ko
echo "\$ readelf -SW hello.ko | grep -E 'init.text|exit.text|modinfo|this_module|versions|ksymtab'"
readelf -SW hello.ko | grep -E 'init.text|exit.text|modinfo|this_module|versions|ksymtab' \
	| sed 's/^ *\[ *[0-9]*\] //'
echo "# multi-file module (endian/Kbuild): two objects, one .ko"
cd "$EX/endian"
run ls kdt_endian_main.o kdt_wire.o kdt_endian.o kdt_endian.ko
echo "\$ cat endian/kdt_endian.mod"; cat kdt_endian.mod

say "Exports: Module.symvers, namespaces, KBUILD_EXTRA_SYMBOLS"
cd "$EX/export"
echo "\$ cat provider/Module.symvers"; cat provider/Module.symvers | sed "s|$EX/||"
echo "\$ modinfo consumer/kdt_consumer.ko"
modinfo consumer/kdt_consumer.ko | sed "s|$EX/||"
echo "\$ nm consumer/kdt_consumer.ko | grep ' U '"
nm consumer/kdt_consumer.ko | grep ' U '
echo
echo "# the consumer built WITHOUT KBUILD_EXTRA_SYMBOLS:"
N=$EX/export/nosyms
rm -rf "$N"; mkdir "$N"; cp consumer/kdt_consumer.c "$N/"
echo 'obj-m += kdt_consumer.o' > "$N/Makefile"
echo "\$ make -C \$KDIR M=nosyms modules    (Makefile: obj-m += kdt_consumer.o only)"
make -C "$KDIR" M="$N" modules 2>&1 \
	| sed -e "s|$EX/export/||g" -e '/Entering\|Leaving/d'
rm -rf "$N"
echo
echo "# a module that uses kdt_calls() without MODULE_IMPORT_NS(\"KDT_DEMO\"):"
echo "\$ make -C \$KDIR M=noimport KBUILD_EXTRA_SYMBOLS=.../provider/Module.symvers modules"
if make -C "$KDIR" M="$EX/export/noimport" \
	KBUILD_EXTRA_SYMBOLS="$EX/export/provider/Module.symvers" modules >"$W/ns.log" 2>&1; then
	echo "unexpected success"; exit 1
fi
sed -e "s|$EX/||g" -e '/Entering\|Leaving/d' "$W/ns.log" | grep -E 'ERROR|error' | head -5
make -s -C "$KDIR" M="$EX/export/noimport" clean

say "sparse: bugs that GCC does not see"
cd "$EX/sparse-demo"
run gcc -Wall -Wextra -c -o "$W/sparse_bugs.o" sparse_bugs.c
echo "\$ sparse -Wbitwise sparse_bugs.c"
sparse -Wbitwise sparse_bugs.c 2>&1 || true
echo "\$ sh \$KDIR/scripts/checker-valid.sh sparse -m64   (1 = usable for C=1)"
sh "$KDIR/scripts/checker-valid.sh" sparse -m64 || true
echo "\$ make -C \$KDIR M=hello C=1 modules"
touch "$EX/hello/hello.c"
make -C "$KDIR" M="$EX/hello" C=1 modules 2>&1 | sed -e "s|$EX/||g" -e '/Entering\|Leaving/d'

say "checkpatch.pl"
sh "$EX/scripts/style-check.sh" "$EX" | sed "s|$KDIR|\$KDIR|g"

say "User-space programs"
cd "$EX/user"
for p in errno_table endian_user; do
	run gcc -Wall -Wextra -O2 -o "$W/$p" $p.c
done
run gcc -Wall -O2 -I"$KDIR/tools/testing/selftests" -I../cmisc -o "$W/misc_test" misc_test.c
cp "$W/errno_table" "$W/endian_user" "$W/misc_test" "$EX/user/"

say "KUnit on User-Mode Linux"
t0=$(date +%s)
mkdir -p "$W/kunit"
sh "$EX/scripts/kunit-intree.sh" "$EX" "$W/kunit" || echo "(kunit step failed: $?)"
echo "(KUnit step: $(( $(date +%s) - t0 )) s)"

say "Boot the lab kernel with virtme-ng and run the tests inside"
cd "$EX"
"$(dirname "$EX")/../lab/vm.sh" sh "$EX/vm-tests.sh"

say "Clean"
for d in hello params usage export/provider export/consumer platform endian \
	 cleanup cmisc rust_hello rust_misc; do
	make -s -C "$KDIR" M="$EX/$d" clean
done
rm -f "$EX/user/errno_table" "$EX/user/endian_user" "$EX/user/misc_test"
echo "done"
