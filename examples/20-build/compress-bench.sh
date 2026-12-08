#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# compress-bench.sh FILE - compress FILE (the stripped kernel, i.e. the
# bzImage payload) with the exact commands of scripts/Makefile.lib and
# time compression and decompression. lzop is used only if installed.
set -eu
f=$1
t=$(mktemp -d)
size=$(stat -c %s "$f")
now() { date +%s%N; }
printf '%-6s %-22s %10s %6s %9s %9s\n' ALGO COMMAND BYTES RATIO COMP_MS DECOMP_MS
bench() { # name "compress cmd" "decompress cmd"
	n=$1 c=$2 d=$3
	tool=${c%% *}
	if ! command -v "$tool" >/dev/null; then
		printf '%-6s %-22s %10s\n' "$n" "$c" "($tool missing)"; return
	fi
	t0=$(now); sh -c "$c" < "$f" > "$t/$n"; t1=$(now)
	sh -c "$d" < "$t/$n" > /dev/null; t2=$(now)
	s=$(stat -c %s "$t/$n")
	printf '%-6s %-22s %10d %5.1f%% %9d %9d\n' "$n" "$c" "$s" \
		"$(echo "$s $size" | awk '{print 100 * $1 / $2}')" \
		$(((t1 - t0) / 1000000)) $(((t2 - t1) / 1000000))
}
printf '%-6s %-22s %10d %5.1f%%\n' none "(stripped vmlinux)" "$size" 100
bench gzip  "gzip -n -f -9"   "gzip -d"
bench bzip2 "bzip2 -9"        "bzip2 -d"
bench lzma  "lzma -9"         "lzma -d"
bench xz    "xz --check=crc32 --threads=1 --x86 --lzma2=dict=128MiB" "xz -d"
bench lzo   "lzop -9"         "lzop -d"
bench lz4   "lz4 -l -9 - -"   "lz4 -d"
bench zstd  "zstd -22 --ultra" "zstd -d"
rm -rf "$t"
