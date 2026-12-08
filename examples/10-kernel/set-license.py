#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""set-license.py - rewrite the "license=" string of a built .ko file.

    python3 -I set-license.py MODULE.ko "Proprietary"

modpost checks MODULE_LICENSE() at build time, but the check that matters is
the one the module loader does at load time on the .modinfo section of the
.ko it receives. This tool edits that section (objcopy --dump-section /
--update-section) to show the loader's own enforcement on a module that
passed modpost. Demonstration only: never ship modules edited this way.
"""
import os
import subprocess
import sys
import tempfile


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    ko, lic = sys.argv[1], sys.argv[2]
    with tempfile.TemporaryDirectory() as tmp:
        sec = os.path.join(tmp, "modinfo")
        subprocess.run(["objcopy", "--dump-section", f".modinfo={sec}", ko,
                        os.path.join(tmp, "unused.o")], check=True)
        with open(sec, "rb") as f:
            entries = f.read().split(b"\0")
        out = []
        for e in entries:
            if e.startswith(b"license="):
                print(f"{ko}: {e.decode()} -> license={lic}")
                e = b"license=" + lic.encode()
            out.append(e)
        with open(sec, "wb") as f:
            f.write(b"\0".join(out))
        subprocess.run(["objcopy", "--update-section", f".modinfo={sec}", ko],
                       check=True)


if __name__ == "__main__":
    main()
