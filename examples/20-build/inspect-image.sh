#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# inspect-image.sh SRCTREE OBJTREE - look inside the files a kernel build
# produces: vmlinux (ELF), System.map, and the x86 bzImage (boot sector +
# setup + PE/COFF header + compressed payload), with file, readelf, nm,
# scripts/extract-vmlinux and scripts/extract-ikconfig.
set -eu
src=$1 o=$2
bz=$o/arch/x86/boot/bzImage
run() { echo "$ $*"; "$@"; }
cd "$o"
echo "$ file vmlinux arch/x86/boot/bzImage"
file vmlinux arch/x86/boot/bzImage | sed 's/BuildID\[sha1\]=[0-9a-f]*, //'
echo "$ readelf -h vmlinux | grep -E 'Class|Type|Machine|Entry'"
readelf -h vmlinux | grep -E 'Class|Type:|Machine|Entry'
echo "$ readelf -lW vmlinux | grep -E 'LOAD|NOTE'"
readelf -lW vmlinux | grep -E '^ *(LOAD|NOTE)'
run size vmlinux
echo "$ readelf -SW vmlinux | wc -l; readelf -SW vmlinux | grep -cE '\.debug_'"
readelf -SW vmlinux | wc -l
readelf -SW vmlinux | grep -cE '\.debug_' || true

# The x86 boot protocol header (Documentation/arch/x86/boot.rst).
python3 - "$bz" <<'EOP'
import struct, sys
d = open(sys.argv[1], 'rb').read()
u8 = lambda o: d[o]
u16 = lambda o: struct.unpack_from('<H', d, o)[0]
u32 = lambda o: struct.unpack_from('<I', d, o)[0]
setup_sects = u8(0x1f1) or 4
print("bzImage header (x86 boot protocol):")
pe = u32(0x3c)
print(f"  0x000 MZ (PE/COFF for the EFI stub): {d[0:2]!r}, "
      f"PE header at 0x{pe:x}: {d[pe:pe+4]!r}")
print(f"  0x1f1 setup_sects    = {setup_sects} -> setup is {(setup_sects+1)*512} bytes")
print(f"  0x1fe boot_flag      = 0x{u16(0x1fe):04x}")
print(f"  0x202 header magic   = {d[0x202:0x206]!r}")
v = u16(0x206)
print(f"  0x206 protocol       = {v >> 8}.{v & 0xff:02d}")
kv = u16(0x20e) + 0x200
print(f"  0x20e kernel_version = {d[kv:d.index(0, kv)].decode()!r}")
print(f"  0x236 xloadflags     = 0x{u16(0x236):x}")
print(f"  0x248 payload_offset = 0x{u32(0x248):x}, payload_length = {u32(0x24c)}")
po = (setup_sects + 1) * 512 + u32(0x248)
magic = d[po:po+4].hex(' ')
kinds = {'1f 8b': 'gzip', '42 5a': 'bzip2', '5d 00': 'lzma', 'fd 37': 'xz',
         '89 4c': 'lzo', '02 21': 'lz4', '28 b5': 'zstd'}
print(f"  payload magic        = {magic} ({kinds.get(magic[:5], '?')})")
print(f"  0x258 pref_address   = 0x{struct.unpack_from('<Q', d, 0x258)[0]:x}")
print(f"  0x260 init_size      = {u32(0x260)} bytes needed to decompress in place")
print(f"  file size            = {len(d)} bytes")
EOP

echo "$ scripts/extract-vmlinux bzImage > vmlinux.extracted && file vmlinux.extracted"
sh "$src/scripts/extract-vmlinux" "$bz" > /tmp/vmlinux.extracted
file /tmp/vmlinux.extracted | sed 's|/tmp/||; s/BuildID\[sha1\]=[0-9a-f]*, //'
echo "$ objcopy -R .comment -S vmlinux vmlinux.stripped; cmp vmlinux.stripped \
vmlinux.extracted"
objcopy -R .comment -S vmlinux /tmp/vmlinux.stripped
cmp /tmp/vmlinux.stripped /tmp/vmlinux.extracted && echo "identical: the payload is \
the stripped vmlinux"
ls -l vmlinux /tmp/vmlinux.extracted | awk '{print $5, $9}' | sed 's|/tmp/||'
rm -f /tmp/vmlinux.extracted /tmp/vmlinux.stripped

echo "$ scripts/extract-ikconfig bzImage | diff - .config && echo same"
sh "$src/scripts/extract-ikconfig" "$bz" | diff - .config >/dev/null && echo same

echo "$ head -n 5 System.map; wc -l System.map"
head -n 5 System.map; wc -l < System.map
echo "$ awk '{print \$2}' System.map | sort | uniq -c | sort -rn | head"
awk '{print $2}' System.map | sort | uniq -c | sort -rn | head -n 8
echo "$ grep -E ' (start_kernel|_text|_etext|_end)\$' System.map"
grep -E ' (start_kernel|_text|_etext|_end)$' System.map
echo "$ nm -n vmlinux | diff - System.map | head -n 4"
nm -n vmlinux | diff - System.map | head -n 4 || true
