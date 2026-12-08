#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# modlicense-survey.sh - MODULE_LICENSE() strings of all the modules of a
# kernel: loadable ones (modinfo on every .ko) and built-in ones
# (modules.builtin.modinfo, a list of NUL-separated "name.key=value" strings).
#
#   sh modlicense-survey.sh [KERNELRELEASE]     (default: 7.3.8)
set -eu
kr=${1:-7.3.8}
dir=/lib/modules/$kr
echo "Loadable modules in $dir: $(find "$dir" -name '*.ko*' | wc -l)"
find "$dir" -name '*.ko*' | sort | while read -r m; do
    modinfo -F license "$m" | head -n 1
done | sort | uniq -c | sort -rn | awk '{ n = $1; $1 = ""; printf "  %5d %s\n", n, substr($0, 2) }'
echo
bm=$dir/modules.builtin.modinfo
echo "Built-in modules (from modules.builtin.modinfo): \
$(tr '\0' '\n' < "$bm" | sed -n 's/^\([^.]*\)\.license=.*/\1/p' | sort -u | wc -l)"
echo "  their license strings (a module may carry several):"
tr '\0' '\n' < "$bm" | sed -n 's/^[^.]*\.license=//p' | sort | uniq -c | sort -rn \
    | awk '{ n = $1; $1 = ""; printf "  %5d %s\n", n, substr($0, 2) }'
echo
echo "Strings accepted as GPL-compatible by include/linux/license.h:"
sed -n 's/.*strcmp(license, "\([^"]*\)").*/  "\1"/p' /opt/linux/include/linux/license.h
