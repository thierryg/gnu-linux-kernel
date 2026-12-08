#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# check-fragment.sh CONFIG FRAGMENT... - report every option requested by the
# fragments whose value is different in the final .config (dependency not
# met, choice overridden, out of range...). Exit status 0 in all cases.
set -eu
config=$1; shift
for f in "$@"; do
	grep -E '^(# )?CONFIG_' "$f" | while IFS= read -r want; do
		sym=$(echo "$want" | sed -E 's/^# //; s/^(CONFIG_[A-Za-z0-9_]+).*/\1/')
		have=$(grep -E "^(# )?${sym}[= ]" "$config" || echo "(absent)")
		[ "$have" = "$want" ] && continue
		echo "$(basename "$f"): requested '$want', got '$have'"
	done
done
