#!/bin/sh
# page-sizes.sh - MMU page sizes each architecture supports, read from the
# Kconfig files of the source tree (HAVE_PAGE_SIZE_* symbols, 6.9+), then the
# page and huge page sizes of the running system.
# usage: page-sizes.sh [KSRC]   (default /opt/linux)
# SPDX-License-Identifier: BSD-3-Clause
set -eu
KSRC=${1:-/opt/linux}

echo "== supported base page sizes per architecture ($KSRC) =="
printf '%-12s %s\n' ARCH "PAGE_SIZE choices (PAGE_SHIFT)"
for kc in "$KSRC"/arch/*/Kconfig; do
    dir=${kc%/Kconfig}
    arch=${dir##*/}
    sizes=$(find "$dir" -name "Kconfig*" -exec cat {} + 2>/dev/null \
        | sed -n 's/.*select HAVE_PAGE_SIZE_\([0-9]*\)KB.*/\1/p' | sort -nu \
        | while read -r k; do
              s=0; v=$((k * 1024))
              while [ "$v" -gt 1 ]; do v=$((v / 2)); s=$((s + 1)); done
              printf '%sK(%s) ' "$k" "$s"
          done)
    printf '%-12s %s\n' "$arch" "${sizes:-?}"
done

echo
echo "== running system =="
echo "getconf PAGESIZE: $(getconf PAGESIZE)"
grep -E '^(Hugepagesize|HugePages_Total)' /proc/meminfo
printf 'huge page sizes: '
ls /sys/kernel/mm/hugepages/ 2>/dev/null | sed 's/hugepages-//' | tr '\n' ' '
echo
if [ -d /sys/kernel/mm/transparent_hugepage ]; then
    printf 'THP: %s, mTHP sizes: ' "$(cat /sys/kernel/mm/transparent_hugepage/enabled)"
    ls -d /sys/kernel/mm/transparent_hugepage/hugepages-* 2>/dev/null \
        | sed 's/.*hugepages-//' | tr '\n' ' '
    echo
else
    echo "THP: not configured in this kernel (CONFIG_TRANSPARENT_HUGEPAGE=n)"
fi
