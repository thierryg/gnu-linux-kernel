#!/bin/sh
# config-check.sh FRAGMENT CONFIG - print the fragment options that CONFIG does not have.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
grep -E '^CONFIG_' "$1" | while IFS= read -r line; do
    opt=${line%%=*}
    want=${line#*=}
    got=$(grep -E "^$opt=" "$2" | cut -d= -f2- || true)
    [ "$want" = n ] && [ -z "$got" ] && continue
    [ "$got" = "$want" ] || echo "config-check: $opt wanted $want, got ${got:-unset}"
done
