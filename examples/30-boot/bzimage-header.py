#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""bzimage-header.py - decode an x86 bzImage: the real-mode setup header read
by boot loaders (Documentation/arch/x86/boot.rst), the compressed payload,
and the PE/COFF header that makes the same file an EFI application (EFI stub).

    python3 -I bzimage-header.py [bzImage]     (default: /opt/linux/arch/x86/boot/bzImage)
"""
import struct
import sys

LOADFLAGS = {0: "LOADED_HIGH", 1: "KASLR_FLAG", 5: "QUIET_FLAG", 6: "KEEP_SEGMENTS",
             7: "CAN_USE_HEAP"}
XLOADFLAGS = {0: "XLF_KERNEL_64", 1: "XLF_CAN_BE_LOADED_ABOVE_4G",
              2: "XLF_EFI_HANDOVER_32", 3: "XLF_EFI_HANDOVER_64", 4: "XLF_EFI_KEXEC",
              5: "XLF_5LEVEL", 6: "XLF_5LEVEL_ENABLED", 7: "XLF_MEM_ENCRYPTION"}
MAGICS = [(b"\x1f\x8b", "gzip"), (b"\x28\xb5\x2f\xfd", "zstd"), (b"\xfd7zXZ", "xz"),
          (b"\x02\x21\x4c\x18", "lz4"), (b"BZh", "bzip2"), (b"\x5d\x00\x00", "lzma"),
          (b"\x89LZO", "lzo"), (b"\x7fELF", "uncompressed ELF")]


def flags(value, names):
    return " ".join(n for b, n in sorted(names.items()) if value & (1 << b)) or "-"


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "/opt/linux/arch/x86/boot/bzImage"
    with open(path, "rb") as f:
        img = f.read()

    def u(fmt, off):
        return struct.unpack_from("<" + fmt, img, off)[0]

    print(f"{path}: {len(img)} bytes")
    print("--- real-mode setup header (offset: field = value)")
    if img[0x202:0x206] != b"HdrS":
        sys.exit("no HdrS signature: not a bzImage")
    setup_sects = u("B", 0x1F1) or 4
    pm_start = (setup_sects + 1) * 512          # start of the protected-mode code
    ver = u("H", 0x206)
    kv = u("H", 0x20E) + 0x200
    kver = img[kv:img.index(b"\0", kv)].decode(errors="replace")
    rows = [
        (0x1F1, "setup_sects", f"{setup_sects} (setup = {pm_start} bytes incl. boot sector)"),
        (0x1F4, "syssize", f"{u('I', 0x1F4)} paragraphs = {u('I', 0x1F4) * 16} bytes"),
        (0x1FE, "boot_flag", f"{u('H', 0x1FE):#06x}"),
        (0x202, "header", "HdrS"),
        (0x206, "version", f"{ver >> 8}.{ver & 0xff:02d} (boot protocol)"),
        (0x20E, "kernel_version", f'"{kver}"'),
        (0x211, "loadflags", f"{u('B', 0x211):#04x} {flags(u('B', 0x211), LOADFLAGS)}"),
        (0x214, "code32_start", f"{u('I', 0x214):#x}"),
        (0x22C, "initrd_addr_max", f"{u('I', 0x22C):#x}"),
        (0x230, "kernel_alignment", f"{u('I', 0x230):#x}"),
        (0x234, "relocatable_kernel", f"{u('B', 0x234)}"),
        (0x235, "min_alignment", f"{u('B', 0x235)} (2^{u('B', 0x235)} bytes)"),
        (0x236, "xloadflags", f"{u('H', 0x236):#06x} {flags(u('H', 0x236), XLOADFLAGS)}"),
        (0x238, "cmdline_size", f"{u('I', 0x238)} bytes max (COMMAND_LINE_SIZE - 1)"),
        (0x248, "payload_offset", f"{u('I', 0x248):#x}"),
        (0x24C, "payload_length", f"{u('I', 0x24C)} bytes"),
        (0x258, "pref_address", f"{u('Q', 0x258):#x}"),
        (0x260, "init_size", f"{u('I', 0x260)} bytes ({u('I', 0x260) >> 20} MiB)"),
        (0x264, "handover_offset", f"{u('I', 0x264):#x}"),
        (0x268, "kernel_info_offset", f"{u('I', 0x268):#x}"),
    ]
    for off, name, val in rows:
        print(f"  {off:#06x} {name:<19} = {val}")

    p = pm_start + u("I", 0x248)
    comp = next((n for m, n in MAGICS if img[p:p + len(m)] == m), "unknown")
    print(f"--- payload at file offset {p:#x}: {comp}, "
          f"{u('I', 0x24C)} bytes, decompressed in place by arch/x86/boot/compressed")
    ki = pm_start + u("I", 0x268)
    if img[ki:ki + 4] == b"LToP":
        print(f"--- kernel_info at file offset {ki:#x}: header \"LToP\", "
              f"size {u('I', ki + 4)}, size_total {u('I', ki + 8)}, "
              f"setup_type_max {u('I', ki + 12):#x}")

    print("--- PE/COFF header (EFI stub)")
    if img[:2] != b"MZ":
        print("  no MZ signature: built without CONFIG_EFI_STUB")
        return
    pe = u("I", 0x3C)
    if img[pe:pe + 4] != b"PE\0\0":
        print("  MZ but no PE header")
        return
    machine, nsec = u("H", pe + 4), u("H", pe + 6)
    optsz, opt = u("H", pe + 20), pe + 24
    magic = u("H", opt)
    entry = u("I", opt + 16)
    subsys = u("H", opt + 68)
    cert_off, cert_size = u("I", opt + 144), u("I", opt + 148)
    print(f"  MZ header, e_lfanew = {pe:#x}: \"PE\\0\\0\"")
    print(f"  Machine = {machine:#06x} ({'x86-64' if machine == 0x8664 else '?'}), "
          f"{nsec} sections, optional header {optsz} bytes, "
          f"magic {magic:#x} ({'PE32+' if magic == 0x20B else 'PE32'})")
    print(f"  AddressOfEntryPoint = {entry:#x}, Subsystem = {subsys} "
          f"({'EFI application' if subsys == 10 else '?'})")
    print(f"  Certificate table: offset {cert_off:#x}, size {cert_size} "
          f"({'signed (Authenticode)' if cert_size else 'not signed'})")
    s = opt + optsz
    print(f"  {'SECTION':<9}{'VADDR':>10}{'VSIZE':>10}{'FILEOFF':>10}{'FILESIZE':>10}")
    for i in range(nsec):
        name = img[s:s + 8].rstrip(b"\0").decode()
        vsize, vaddr, rsize, roff = struct.unpack_from("<IIII", img, s + 8)
        print(f"  {name:<9}{vaddr:>#10x}{vsize:>10}{roff:>#10x}{rsize:>10}")
        s += 40


if __name__ == "__main__":
    main()
