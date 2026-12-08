#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""mkdtbo.py OUT - write the flattened device tree (FDT, DTB format v17)
of vprop-overlay.dtso without needing dtc. Shows what a .dtbo contains:
a header, a memory reservation map, a structure block (BEGIN_NODE, PROP,
END_NODE tokens) and a strings block holding the property names."""
import struct
import sys

FDT_MAGIC, BEGIN_NODE, END_NODE, PROP, END = 0xD00DFEED, 1, 2, 3, 9


def s(text):
    return text.encode() + b"\0"


def cells(*vals):
    return b"".join(struct.pack(">I", v) for v in vals)


# (node name, [(property, value bytes)], [children])
TREE = ("", [], [
    ("fragment@0", [("target-path", s("/"))], [
        ("__overlay__", [], [
            ("vprop-sensor", [
                ("compatible", s("example,vprop")),
                ("label", s("dt-sensor")),
                ("sample-rate-hz", cells(100)),
                ("channels", cells(2, 3, 5)),
            ], []),
        ]),
    ]),
])


def pad4(b):
    return b + b"\0" * (-len(b) % 4)


def build():
    strings, offsets, out = b"", {}, b""

    def stroff(name):
        nonlocal strings
        if name not in offsets:
            offsets[name] = len(strings)
            strings += s(name)
        return offsets[name]

    def node(n):
        name, props, kids = n
        blob = struct.pack(">I", BEGIN_NODE) + pad4(s(name))
        for pname, val in props:
            blob += struct.pack(">III", PROP, len(val), stroff(pname))
            blob += pad4(val)
        for k in kids:
            blob += node(k)
        return blob + struct.pack(">I", END_NODE)

    dt_struct = node(TREE) + struct.pack(">I", END)
    rsvmap = b"\0" * 16
    off_rsv = 40
    off_struct = off_rsv + len(rsvmap)
    off_strings = off_struct + len(dt_struct)
    total = off_strings + len(strings)
    hdr = struct.pack(">10I", FDT_MAGIC, total, off_struct, off_strings,
                      off_rsv, 17, 16, 0, len(strings), len(dt_struct))
    return hdr + rsvmap + dt_struct + strings


if __name__ == "__main__":
    with open(sys.argv[1], "wb") as f:
        f.write(build())
