#!/usr/bin/env python3
# mkiso.py - write a minimal ISO 9660 image (one file in the root directory)
# so that a block driver can be tested with a real "mount" when the lab
# kernel has no ext2/3/4 or FAT driver built in (CONFIG_ISO9660_FS=y is).
#
#   mkiso.py OUTPUT NAME CONTENT-FILE      (NAME like HELLO.TXT)
# SPDX-License-Identifier: BSD-3-Clause
import struct
import sys

SECTOR = 2048


def both16(v):
    return struct.pack("<H", v) + struct.pack(">H", v)


def both32(v):
    return struct.pack("<I", v) + struct.pack(">I", v)


def dirrec(name, lba, size, is_dir):
    date = bytes([126, 12, 8, 12, 0, 0, 0])          # 2026-12-08 12:00:00 UTC
    rec = (bytes([0, 0]) + both32(lba) + both32(size) + date +
           bytes([2 if is_dir else 0, 0, 0]) + both16(1) +
           bytes([len(name)]) + name)
    if len(rec) % 2:                                 # records have even length
        rec += b"\0"
    return bytes([len(rec)]) + rec[1:]               # byte 0: record length


def pad(data, n=SECTOR):
    return data + b"\0" * (-len(data) % n)


def main():
    out, name, src = sys.argv[1], sys.argv[2].upper(), sys.argv[3]
    content = open(src, "rb").read()
    root_lba, file_lba = 20, 21
    nsect = file_lba + (len(content) + SECTOR - 1) // SECTOR
    root = (dirrec(b"\0", root_lba, SECTOR, True) +
            dirrec(b"\1", root_lba, SECTOR, True) +
            dirrec(name.encode() + b";1", file_lba, len(content), False))
    ptl = bytes([1, 0]) + struct.pack("<IH", root_lba, 1) + b"\0\0"
    ptm = bytes([1, 0]) + struct.pack(">IH", root_lba, 1) + b"\0\0"
    stamp = b"2026120812000000\0"
    pvd = (b"\1CD001\1\0" + b"LINUX".ljust(32) + b"DRV60".ljust(32) +
           b"\0" * 8 + both32(nsect) + b"\0" * 32 + both16(1) + both16(1) +
           both16(SECTOR) + both32(len(ptl)) + struct.pack("<I", 18) +
           b"\0" * 4 + struct.pack(">I", 19) + b"\0" * 4 +
           dirrec(b"\0", root_lba, SECTOR, True) + b" " * 128 * 4 +
           b" " * 37 * 3 + stamp * 4 + b"\1")
    term = b"\xffCD001\1"
    img = (b"\0" * SECTOR * 16 + pad(pvd) + pad(term) + pad(ptl) + pad(ptm) +
           pad(root) + pad(content))
    with open(out, "wb") as f:
        f.write(img)
    print(f"{out}: {len(img)} bytes, {nsect} sectors, file {name} "
          f"({len(content)} bytes)")


main()
