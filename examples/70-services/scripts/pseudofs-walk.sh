#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# pseudofs-walk.sh - print every readable regular file under the given
# procfs/sysfs/debugfs directories as "path = value" (first line only),
# marking write-only attributes. Useful to snapshot a driver's state.
#
#   [DEPTH=N] pseudofs-walk.sh DIR...   (default depth 3)
set -eu
for top in "$@"; do
    find "$top" -maxdepth "${DEPTH:-3}" \( -type f -o -type l \) 2>/dev/null |
    sort | while read -r f; do
        [ -f "$f" ] || continue
        mode=$(stat -c %a "$f")
        case $mode in
        200|220|222) printf '%-48s (write-only, mode %s)\n' "$f" "$mode" ;;
        *) v=$(head -c 200 "$f" 2>/dev/null | head -1 | tr -cd '[:print:]') ||
               v="(unreadable)"
           printf '%-48s = %s\n' "$f" "$v" ;;
        esac
    done
done
