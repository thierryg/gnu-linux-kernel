#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# cross-arm64.sh SRCTREE OUTDIR FRAGDIR - cross-compile an arm64 kernel on
# x86_64 with LLVM=1: clang is a cross compiler by design (one binary, all
# targets), so no aarch64-linux-gnu- toolchain (CROSS_COMPILE) is needed.
# Then wrap the result for U-Boot: legacy uImage and FIT (mkimage).
set -eu
src=$1 o=$2 frag=$3
cd "$src"
export KBUILD_BUILD_USER=lab KBUILD_BUILD_HOST=kdt-lab
export KBUILD_BUILD_TIMESTAMP='Tue Dec  8 12:00:00 UTC 2026'
echo "$ command -v aarch64-linux-gnu-gcc || echo 'no GNU cross compiler installed'"
command -v aarch64-linux-gnu-gcc || echo 'no GNU cross compiler installed'
echo "$ make ARCH=arm64 LLVM=1 O=$o tinyconfig"
make -s ARCH=arm64 LLVM=1 O="$o" tinyconfig
scripts/kconfig/merge_config.sh -m -O "$o" "$o/.config" "$frag/arm64-tiny.config" \
	>/dev/null
make -s ARCH=arm64 LLVM=1 O="$o" olddefconfig
echo "$ grep -E \
'CONFIG_(CC_IS_CLANG|CLANG_VERSION|LD_IS_LLD|AS_IS_LLVM|EFI_ZBOOT|KERNEL_ZSTD)=' .config"
syms='CC_IS_CLANG|CLANG_VERSION|LD_IS_LLD|AS_IS_LLVM|EFI_ZBOOT|KERNEL_ZSTD'
grep -E "^CONFIG_($syms)=" "$o/.config"
echo "$ make ARCH=arm64 LLVM=1 O=$o -j$(nproc) Image Image.gz vmlinuz.efi"
t0=$(date +%s)
make -s ARCH=arm64 LLVM=1 O="$o" -j"$(nproc)" Image Image.gz vmlinuz.efi
echo "cross build: $(( $(date +%s) - t0 )) s"
cd "$o"
echo "$ file vmlinux arch/arm64/boot/{Image,Image.gz,vmlinuz.efi}"
file vmlinux arch/arm64/boot/Image arch/arm64/boot/Image.gz arch/arm64/boot/vmlinuz.efi |
	sed 's/BuildID\[sha1\]=[0-9a-f]*, //'
echo "$ ls -l arch/arm64/boot"
ls -l arch/arm64/boot/Image arch/arm64/boot/Image.gz arch/arm64/boot/vmlinuz.efi | \
	awk '{print $5, $9}'
echo "$ readelf -p .comment vmlinux"
readelf -p .comment vmlinux | grep -v '^$' | sed 's/^ *//'
# arm64 Image header (Documentation/arch/arm64/booting.rst)
python3 - arch/arm64/boot/Image <<'EOP'
import struct, sys
d = open(sys.argv[1], 'rb').read(64)
code0, code1, text_offset, image_size, flags = struct.unpack_from('<IIQQQ', d, 0)
print(f"Image header: text_offset=0x{text_offset:x} image_size={image_size} "
      f"flags=0x{flags:x} magic={d[56:60]!r} (\"ARM\\x64\")")
EOP
# EFI zboot header: "MZ", then "zimg", payload offset/size, compression name
python3 - arch/arm64/boot/vmlinuz.efi <<'EOP'
import struct, sys
d = open(sys.argv[1], 'rb').read(64)
off, size = struct.unpack_from('<II', d, 8)
print(f"vmlinuz.efi header: {d[0:2]!r} {d[4:8]!r} payload at 0x{off:x}, "
      f"{size} bytes, compression {d[24:32].rstrip(bytes(1)).decode()!r}")
EOP

# U-Boot wrappers. The legacy uImage has a 64-byte header (load/entry
# addresses, CRC); FIT is a device tree blob that can carry kernel, DTBs,
# initramfs and signatures. arm64 has no uImage make target: use mkimage.
cd arch/arm64/boot
echo "$ mkimage -A arm64 -O linux -T kernel -C none -a 0x40200000 -e 0x40200000 -n \
Linux-tiny -d Image uImage"
mkimage -A arm64 -O linux -T kernel -C none -a 0x40200000 -e 0x40200000 \
	-n "Linux-7.3.8-tiny" -d Image uImage | grep -v '^Created'
echo "$ mkimage -f auto -A arm64 -O linux -T kernel -C gzip -a 0x40200000 -e \
0x40200000 -d Image.gz image.itb"
mkimage -f auto -A arm64 -O linux -T kernel -C gzip -a 0x40200000 \
	-e 0x40200000 -n "Linux-7.3.8-tiny" -d Image.gz image.itb | grep -v \
		'^FIT description'
