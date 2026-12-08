#!/bin/sh
# page_owner.sh - who allocated each page (CONFIG_PAGE_OWNER, page_owner=on),
# summarized by tools/mm/page_owner_sort.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
. "$(dirname "$0")/lib.sh"
P=/sys/kernel/debug/page_owner
SORT=${PAGE_OWNER_SORT:-/work/page_owner_sort}
load
md pages 300
echo "\$ head -14 $P"
head -14 $P
echo "\$ cat $P > /tmp/po.txt; page_owner_sort -t /tmp/po.txt /tmp/po_sorted.txt"
cat $P > /tmp/po.txt
"$SORT" -t /tmp/po.txt /tmp/po_sorted.txt > /dev/null 2>&1 || echo "(page_owner_sort failed: $?)"
echo "\$ grep -B1 -A6 md_pages /tmp/po_sorted.txt | head -10"
grep -B1 -A6 md_pages /tmp/po_sorted.txt | head -10 || true
echo "-- pages per allocating module, from the raw file"
echo "\$ grep -c memdebug_demo /tmp/po.txt"
grep -c memdebug_demo /tmp/po.txt || true
run sh -c "cat /sys/kernel/debug/page_owner_stacks/show_stacks 2>/dev/null | grep -B2 -A6 md_pages | head -12"
