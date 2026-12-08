#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# run.sh - Part II examples (getting, configuring, building, installing,
# packaging and live-patching the kernel). Run from the repository root in
# the lab container:
#   tar c lab examples/20-build | docker run --rm -i --device /dev/kvm \
#     -e VM_CPUS=2 -e VM_MEM=1G lab/kernel:7.3 \
#     sh -c 'tar x && sh examples/20-build/run.sh'
# Needs network access (cdn.kernel.org, git.kernel.org, PyPI, Debian).
set -eu
ex=$(cd "$(dirname "$0")" && pwd)
root=$(pwd)
ver=${KERNEL_VERSION:-7.3.8}
lab=/opt/linux
w=/tmp/kb               # scratch: sources, O= build trees
out=/work/out20         # shared with the VM
rm -rf "$w" "$out"; mkdir -p "$w" "$out"
src=$w/linux-$ver
section() { echo; echo "########## $*"; }
step() { sh "$@" || echo "!!! $(basename "$1") failed with status $?"; }
SECONDS_START=$(date +%s)

section "II.1 toolchain"
step "$ex/toolchain-check.sh" "$lab"

section "II.5/II.9/II.10 reference listings: make help, dkms, kernel hooks"
echo "$ make -C $lab help | sed -n '/^Configuration targets/,/^Other generic/p'"
make -s -C "$lab" help | sed -n '/^Configuration targets/,/^Other generic/p' |
	grep -v '^Other generic'
echo "$ make -C $lab help | sed -n '/^Kernel packaging/,/^Documentation/p'"
make -s -C "$lab" help | sed -n '/^Kernel packaging/,/^Documentation/p' |
	grep -v '^Documentation'
echo "$ dkms --help"
dkms --help 2>&1 | head -n 12
echo "$ cat /etc/kernel/postinst.d/dkms"
cat /etc/kernel/postinst.d/dkms
echo "$ ls /etc/kernel/*.d/"
ls /etc/kernel/*.d/

section "II.2 download and verify the release tarball"
step "$ex/verify-tarball.sh" "$ver" "$w"

section "II.2 git: stable tags, describe, worktree, bisect"
step "$ex/git-demo.sh" "$w/git-demo"

section "II.2 pitfall: O= needs a clean source tree"
echo "$ make -C $lab O=$w/x tinyconfig"
make -C "$lab" O="$w/x" tinyconfig 2>&1 | grep -E '^\*\*\*|Error' | head -n 4 || true

section "II.3 quilt and patch"
step "$ex/quilt-demo.sh" "$src" "$ex/kdemo"

section "II.3 git format-patch, checkpatch, get_maintainer, b4"
/opt/venv/bin/pip install -q b4 >/dev/null 2>&1 || echo "b4 not installable"
step "$ex/patch-workflow.sh" "$src" "$w/dl/linux-$ver.tar.xz" "$w/patch"

section "II.5 configuration"
step "$ex/kconfig-demo.sh" "$src" "$w/cfg" "$ex/fragments"
section "II.5 Kconfig symbol lookup"
step "$ex/kconfig-lookup.sh" "$src" "$w/cfg/tiny64/.config" KDEMO KDEMO_STATS CRC32 \
	LIVEPATCH

section "II.7 build the tiny kernel"
step "$ex/build-tiny.sh" "$src" "$w/cfg/tiny64"
section "II.7 boot it"
step "$ex/boot-tiny.sh" "$w/cfg/tiny64" "$ex/tiny-init.sh"

section "II.7 cross-compile for arm64 with LLVM=1"
step "$ex/cross-arm64.sh" "$src" "$w/arm64" "$ex/fragments"

section "II.8 output files: tiny kernel"
step "$ex/inspect-image.sh" "$src" "$w/cfg/tiny64"
section "II.8 output files: lab kernel"
step "$ex/inspect-image.sh" "$lab" "$lab" 2>&1 | sed -n \
	-e '/^\$ file/,/^\$ readelf -lW/p' -e '/bzImage header/,/file size/p' \
	-e '/^\$ head -n 5 System.map/,$p'
echo "$ ls -l $lab/vmlinux* $lab/arch/x86/boot/compressed/vmlinux.bin*"
ls -l "$lab"/vmlinux "$lab"/vmlinux.a "$lab"/vmlinux.o "$lab"/vmlinux.unstripped \
	"$lab"/arch/x86/boot/compressed/vmlinux.bin* | awk '{print $5, $9}'
section "II.8 compression algorithms on the lab kernel payload"
step "$ex/compress-bench.sh" "$lab/arch/x86/boot/compressed/vmlinux.bin"

section "II.7 Kbuild: external modules"
cp -r "$ex/kbuild-demo" "$out/kbuild-demo"
cd "$out/kbuild-demo"
echo "$ make -C $lab M=\$PWD W=1 modules"
make -C "$lab" M="$PWD" W=1 modules 2>&1 | grep -v -E 'Entering|Leaving'
echo "$ make -C $lab M=\$PWD C=1 modules   (sparse)"
make -C "$lab" M="$PWD" C=1 modules 2>&1 | grep -E 'sparse|CHECK' || true
echo "$ cat modules.order Module.symvers"
cat modules.order Module.symvers
echo "$ grep -A3 'modversion_info' kbd_user.mod.c"
grep -A4 '__versions' kbd_user.mod.c | head -n 8
echo "$ modprobe --dump-modversions kbd_user.ko | grep kbd_"
modprobe --dump-modversions kbd_user.ko | grep kbd_
echo "$ modinfo kbd_user.ko | grep -E 'depends|import_ns|vermagic|srcversion'"
modinfo kbd_user.ko | grep -E '^(depends|import_ns|vermagic|srcversion):'
echo "$ make -C $lab M=\$PWD compile_commands.json && grep -c '\"file\"' \
compile_commands.json"
make -s -C "$lab" M="$PWD" compile_commands.json
grep -c '"file"' compile_commands.json
echo "$ make -C $lab M=\$PWD LLVM=1 modules   (pitfall: compiler mismatch)"
make -C "$lab" M="$PWD" LLVM=1 modules 2>&1 | grep -iE 'error|warning|differ' | head \
	-n 4 || true
make -s -C "$lab" M="$PWD" modules >/dev/null 2>&1   # back to the GCC objects
cd "$root"

section "II.12 livepatch module build"
cp -r "$ex/livepatch/klp_version" "$out/klp_version"
make -s -C "$lab" M="$out/klp_version" W=1 modules
echo "$ modinfo klp_version.ko | grep -E 'livepatch|vermagic'"
modinfo "$out/klp_version/klp_version.ko" | grep -E '^(livepatch|vermagic):'
echo "$ scripts/livepatch/klp-build --help | head -n 12"
bash "$lab/scripts/livepatch/klp-build" --help 2>&1 | head -n 12 || true

section "II.10 DKMS"
step "$ex/dkms-demo.sh" "$ex/dkms/kdemo_dkms-1.0" 7.3.8 7.3.8-kasan
echo "$ dkms generate_mok"
dkms generate_mok 2>&1 || true
ls -l /var/lib/dkms/mok.* 2>/dev/null | awk '{print $5, $9}'

section "II.9 module and image signing"
step "$ex/module-sign-demo.sh" "$lab" /lib/modules/7.3.8/updates/dkms/kdemo_dkms.ko \
	"$lab/arch/x86/boot/bzImage" "$out/sign"

section "II.9 install and packaging"
step "$ex/install-demo.sh" "$src" "$w/cfg/tiny64" "$lab" "$w/inst"
section "II.11 package formats (same module, several distributions)"
step "$ex/pkg-formats-demo.sh" "$ex" "$src" "$w/cfg/tiny64" 7.3.8 "$w/pkg"

section "VM session on the lab kernel"
VM_CPUS=${VM_CPUS:-2} VM_MEM=${VM_MEM:-1G} sh "$root/lab/vm.sh" \
	sh "$ex/vm-inner.sh" "$ex" "$out" 2>&1 | tr -d '\r'

section "II.6 localmodconfig from the VM's lsmod"
step "$ex/localmodconfig-demo.sh" "$src" "$lab/.config" "$out/lsmod.txt" "$w/lmc"

section "II.10 DKMS cleanup"
step "$ex/dkms-cleanup.sh" kdemo_dkms 1.0 7.3.8

echo; echo "total run time: $(( $(date +%s) - SECONDS_START )) s"
