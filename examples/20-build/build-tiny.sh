#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# build-tiny.sh SRCTREE OUTDIR - build the configured tree of OUTDIR (see
# kconfig-demo.sh) out of tree, with fixed build identity variables so that
# the result is reproducible, and measure it. Then show what an incremental
# rebuild does and why (V=2), and single-target builds.
set -eu
src=$1 o=$2
cd "$src"
export KBUILD_BUILD_USER=lab KBUILD_BUILD_HOST=kdt-lab
export KBUILD_BUILD_TIMESTAMP='Tue Dec  8 12:00:00 UTC 2026'
jobs=$(nproc)
now() { date +%s.%N; }
elapsed() { echo "$1 $(now)" | awk '{printf "%.1f s\n", $2 - $1}'; }

echo "$ make O=$o -j$jobs   (KBUILD_BUILD_USER/HOST/TIMESTAMP fixed)"
t0=$(now)
make -s O="$o" -j"$jobs"
echo "full build: $(elapsed "$t0") wall time on $jobs CPUs"
echo "$ make -s O=$o kernelrelease image_name"
make -s O="$o" kernelrelease
make -s O="$o" image_name
echo "$ ls -l vmlinux System.map arch/x86/boot/bzImage"
(cd "$o" && ls -l vmlinux System.map arch/x86/boot/bzImage | awk '{print $5, $9}')
echo "$ find $o -name '*.o' | wc -l"
find "$o" -name '*.o' | wc -l

echo "$ make O=$o -j$jobs   (nothing changed)"
t0=$(now); make -s O="$o" -j"$jobs"; echo "no-op build: $(elapsed "$t0")"

echo "$ touch drivers/misc/kdemo/kdemo_stats.c && make O=$o V=2 2>&1 | grep -E \
'kdemo|vmlinux |bzImage'"
touch drivers/misc/kdemo/kdemo_stats.c
t0=$(now)
make O="$o" -j"$jobs" V=2 2>&1 | grep -E \
	'^ *(CC|LD|AR).*kdemo|due to.*kdemo|^ *(LD|BUILD).*(vmlinux|bzImage)$' |
	sed 's/^ */  /' | head -n 12 || true
echo "incremental build: $(elapsed "$t0")"

echo "$ make O=$o drivers/misc/kdemo/kdemo_main.i && grep -n 'bonjour' kdemo_main.i \
| head -n 2"
make -s O="$o" drivers/misc/kdemo/kdemo_main.i
grep -n 'bonjour' "$o/drivers/misc/kdemo/kdemo_main.i" | head -n 2
echo "$ make O=$o drivers/misc/kdemo/kdemo_main.s && grep -c '^[[:space:]]call' \
kdemo_main.s"
make -s O="$o" drivers/misc/kdemo/kdemo_main.s
grep -c '^[[:space:]]call' "$o/drivers/misc/kdemo/kdemo_main.s"
echo "$ cat $o/drivers/misc/kdemo/.kdemo_main.o.cmd | head -c 300"
head -c 300 "$o/drivers/misc/kdemo/.kdemo_main.o.cmd"; echo " ..."
echo "$ grep -c 'include/config/' .kdemo_main.o.cmd; grep 'include/config/KDEMO' \
.kdemo_main.o.cmd"
grep -c 'include/config/' "$o/drivers/misc/kdemo/.kdemo_main.o.cmd"
grep 'include/config/KDEMO' "$o/drivers/misc/kdemo/.kdemo_main.o.cmd" | sed 's/^ *//'
echo "$ ar t drivers/misc/kdemo/built-in.a; ar t drivers/misc/built-in.a | grep kdemo"
ar t "$o/drivers/misc/kdemo/built-in.a"
ar t "$o/drivers/misc/built-in.a" | grep kdemo
