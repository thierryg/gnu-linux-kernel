#!/bin/sh
# meminfo-decode.sh - decode the kernel's memory statistics files.
#   /proc/zoneinfo   zones: size, free pages, watermarks
#   /proc/buddyinfo  free blocks per order -> MiB, largest free block
#   /proc/slabinfo   biggest slab caches, kmalloc size classes
#   /sys/kernel/slab merged caches (aliases)
#   /proc/meminfo    the lines that matter for kernel memory
#   /proc/vmallocinfo vmalloc users
# usage: meminfo-decode.sh [zones|all]   (root needed for slabinfo/vmallocinfo)
# SPDX-License-Identifier: BSD-3-Clause
set -eu
what=${1:-all}
PAGE_KB=$(($(getconf PAGESIZE) / 1024))

echo "== zones (/proc/zoneinfo), sizes in MiB =="
awk -v pk="$PAGE_KB" '
  /^Node/ {node=$2; sub(",","",node); zone=$4}
  /^  pages free/ {free[zone]=$3}
  /^        min /  {mn[zone]=$2}
  /^        low /  {lo[zone]=$2}
  /^        high / {hi[zone]=$2}
  /^        spanned/ {sp[zone]=$2}
  /^        present/ {pr[zone]=$2}
  /^        managed/ {mg[zone]=$2; order[++n]=zone}
  END {
    printf "%-8s %9s %9s %9s %9s  %s\n", "zone", "spanned", "present", "managed",
           "free", "watermarks min/low/high (pages)"
    for (i = 1; i <= n; i++) { z = order[i]
      printf "%-8s %9.1f %9.1f %9.1f %9.1f  %d/%d/%d\n", z, sp[z]*pk/1024,
             pr[z]*pk/1024, mg[z]*pk/1024, free[z]*pk/1024, mn[z], lo[z], hi[z] }
  }' /proc/zoneinfo
[ "$what" = zones ] && exit 0

echo
echo "== buddy allocator (/proc/buddyinfo): free blocks per order =="
awk -v pk="$PAGE_KB" '
  { zone=$4; total=0; big=-1; line=""
    for (o = 0; $(5+o) != ""; o++) {
      n=$(5+o); total += n * 2^o; if (n > 0) big = o
      line = line sprintf(" %d", n) }
    printf "%-7s orders 0..%d:%s\n", zone, o-1, line
    printf "        free %.1f MiB, largest free block: order %d = %d KiB\n",
           total*pk/1024, big, (big >= 0 ? 2^big*pk : 0) }' /proc/buddyinfo

if [ -r /proc/slabinfo ]; then
    echo
    echo "== top 10 slab caches by memory (/proc/slabinfo) =="
    awk 'NR > 2 {printf "%-28s %8d objs x %5d B = %8.1f KiB\n", $1, $3, $4, $3*$4/1024}' \
        /proc/slabinfo | sort -k8,8nr | head -10
    echo
    echo "== kmalloc size classes (name, object size, objects in use / allocated) =="
    awk '$1 ~ /^kmalloc-[0-9]+k?$/ {printf "%-14s %6d B %8d / %d\n", $1, $4, $2, $3}' \
        /proc/slabinfo | sort -k2,2n
fi

echo
echo "== /sys/kernel/slab: caches merged into a shared cache (aliases) =="
merged=$(find /sys/kernel/slab -maxdepth 1 -type l | wc -l)
real=$(find /sys/kernel/slab -maxdepth 1 -mindepth 1 -type d | wc -l)
echo "$real real caches, $merged names that are aliases (slab merging)"
for c in kmalloc-64 kmalloc-1k kmalloc-8k; do
    d=/sys/kernel/slab/$c
    [ -d "$d" ] && printf '%-12s object_size %5s slab order %s objs_per_slab %s\n' \
        "$c" "$(cat "$d/object_size")" "$(cat "$d/order")" "$(cat "$d/objs_per_slab")"
done

echo
echo "== /proc/meminfo (kernel-side lines) =="
keys='MemTotal|MemFree|MemAvailable|Buffers|Cached|AnonPages|Shmem|Slab|SReclaimable'
keys="$keys|SUnreclaim|KernelStack|PageTables|SecPageTables|VmallocTotal|VmallocUsed"
keys="$keys|Percpu|AnonHugePages|DirectMap4k|DirectMap2M|DirectMap1G"
grep -E "^($keys):" \
    /proc/meminfo

if [ -r /proc/vmallocinfo ]; then
    echo
    echo "== vmalloc users (/proc/vmallocinfo), top 8 callers by size =="
    awk '{split($3,f,"+"); c=f[1]; n[c]++; s[c]+=$2}
         END{for (c in n) printf "%-32s %4d areas %9.1f KiB\n", c, n[c], s[c]/1024}' \
        /proc/vmallocinfo | sort -k4,4nr | head -8
fi
