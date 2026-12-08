#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""flamegraph.py - collapse "perf script" stacks and draw a flame graph SVG.

  perf script | flamegraph.py --collapse > out.folded
  flamegraph.py out.folded > out.svg

A minimal re-implementation of the idea of Brendan Gregg's FlameGraph
(stackcollapse-perf.pl + flamegraph.pl): each sampled stack becomes one
line "root;caller;callee count"; in the SVG the x axis is the share of
samples (not time), the y axis the stack depth.
"""
import sys, html, zlib

def collapse(lines):
    counts, stack, comm = {}, [], None
    for line in lines:
        line = line.rstrip()
        if not line:
            if comm and stack:
                key = ";".join([comm] + stack[::-1])
                counts[key] = counts.get(key, 0) + 1
            stack, comm = [], None
        elif comm is None and not line.startswith(("\t", " ")):
            comm = line.split()[0]
        elif comm is not None:
            parts = line.split()
            if len(parts) >= 2:
                sym = parts[1].split("+0x")[0]
                if parts[-1].startswith("([kernel"):
                    sym += "_[k]"
                stack.append(sym)
    if comm and stack:
        key = ";".join([comm] + stack[::-1])
        counts[key] = counts.get(key, 0) + 1
    for k, v in sorted(counts.items()):
        print(f"{k} {v}")

def svg(folded, width=1200, row=16):
    root = {"n": "all", "v": 0, "c": {}}
    for line in folded:
        stack, _, cnt = line.rstrip().rpartition(" ")
        if not stack:
            continue
        cnt = int(cnt)
        node = root
        root["v"] += cnt
        for f in stack.split(";"):
            node = node["c"].setdefault(f, {"n": f, "v": 0, "c": {}})
            node["v"] += cnt
    rects, depth = [], [0]
    def walk(node, x, d):
        depth[0] = max(depth[0], d)
        rects.append((x, d, node))
        for child in sorted(node["c"].values(), key=lambda c: c["n"]):
            walk(child, x, d + 1)
            x += child["v"]
    walk(root, 0, 0)
    total = root["v"] or 1
    height = (depth[0] + 2) * row
    out = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" '
           f'height="{height}" font-family="DejaVu Sans" font-size="11">']
    for x, d, node in rects:
        w = node["v"] * width / total
        if w < 0.5:
            continue
        y = height - (d + 1) * row
        h = zlib.crc32(node["n"].encode()) & 0xff
        kernel = node["n"].endswith("_[k]")
        fill = f"rgb(230,{100 + h % 100},{40 + h % 60})" if not kernel else \
               f"rgb({200 + h % 50},{120 + h % 60},60)"
        label = html.escape(node["n"])
        pct = 100.0 * node["v"] / total
        out.append(f'<g><title>{label} ({node["v"]} samples, {pct:.1f}%)</title>'
                   f'<rect x="{x * width / total:.1f}" y="{y}" width="{w:.1f}" '
                   f'height="{row - 1}" fill="{fill}"/>')
        if w > 40:
            out.append(f'<text x="{x * width / total + 2:.1f}" y="{y + row - 4}">'
                       f'{label[: int(w / 7)]}</text>')
        out.append("</g>")
    out.append("</svg>")
    print("\n".join(out))

if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--collapse":
        collapse(sys.stdin)
    else:
        svg(open(sys.argv[1]) if len(sys.argv) > 1 else sys.stdin)
