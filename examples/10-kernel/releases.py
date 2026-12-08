#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""releases.py - read kernel.org's releases.json and classify kernel versions.

    python3 -I releases.py FILE.json [VERSION...]

FILE.json is a copy of https://www.kernel.org/releases.json (the run.sh of
this directory has no network: it reads releases-2026-12-08.json, fetched on
2026-12-08; refresh it with "curl -fsSO https://www.kernel.org/releases.json").
For each VERSION, say which branch it belongs to and whether it is current.
"""
import datetime
import json
import re
import sys


def parse(v):
    """'7.4-rc6' -> (7, 4, 0, 6); '6.12.121' -> (6, 12, 121, None)."""
    m = re.match(r"^(\d+)\.(\d+)(?:\.(\d+))?(?:-rc(\d+))?", v)
    if not m:
        return None
    a, b, c, rc = m.groups()
    return int(a), int(b), int(c or 0), (int(rc) if rc else None)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    with open(sys.argv[1], encoding="utf-8") as f:
        data = json.load(f)
    rel = data["releases"]
    latest = data.get("latest_stable", {}).get("version", "?")
    print(f"latest_stable: {latest}")
    print(f"{'MONIKER':<11}{'VERSION':<14}{'RELEASED':<12}{'EOL':<5}SOURCE")
    for r in rel:
        print(f"{r['moniker']:<11}{r['version']:<14}{r['released']['isodate']:<12}"
              f"{'yes' if r['iseol'] else 'no':<5}{r['source'] or '-'}")
    newest = max(datetime.date.fromisoformat(r["released"]["isodate"]) for r in rel)
    print(f"(newest entry dated {newest})")

    branches = {}                    # (major, minor) -> entry, for stable/longterm
    for r in rel:
        p = parse(r["version"])
        if p and r["moniker"] in ("stable", "longterm"):
            branches[p[:2]] = (r, p)
    mainline = next((r for r in rel if r["moniker"] == "mainline"), None)

    for v in sys.argv[2:]:
        p = parse(v)
        if p is None:
            print(f"{v}: not a kernel version")
            continue
        if mainline and parse(mainline["version"])[:2] == p[:2]:
            what = (f"mainline {mainline['version']} cycle"
                    + ("" if v == mainline["version"] else ", not the latest -rc"))
        elif p[:2] in branches:
            r, q = branches[p[:2]]
            state = "EOL" if r["iseol"] else "maintained"
            if p[2] == q[2]:
                what = f"{r['moniker']} {p[0]}.{p[1]}.y, latest ({state})"
            else:
                what = (f"{r['moniker']} {p[0]}.{p[1]}.y ({state}), "
                        f"{q[2] - p[2]} releases behind {r['version']}")
        else:
            what = "branch no longer listed: end of life on kernel.org"
        print(f"{v:<14} {what}")


if __name__ == "__main__":
    main()
