#!/bin/sh
# blkinfo.sh - what the block layer knows about a disk: size and limits from
# /sys/block/DISK/queue (they come from struct queue_limits), the blk-mq
# hardware queues and their CPU mapping, I/O statistics, and blockdev's view.
#
#   blkinfo.sh kramdisk0
# SPDX-License-Identifier: BSD-3-Clause
set -eu
d=$1
s=/sys/block/$d
[ -d "$s" ] || { echo "no $s" >&2; exit 1; }

echo "$d: dev $(cat "$s/dev"), $(cat "$s/size") sectors of 512 bytes," \
	"removable=$(cat "$s/removable") ro=$(cat "$s/ro")"
for f in logical_block_size physical_block_size minimum_io_size \
	 max_hw_sectors_kb max_sectors_kb max_segments discard_granularity \
	 discard_max_hw_bytes write_zeroes_max_bytes rotational nr_requests \
	 scheduler io_poll write_cache nomerges; do
	[ -r "$s/queue/$f" ] && printf '  queue/%-22s %s\n' "$f" "$(cat "$s/queue/$f")"
done
if [ -d "$s/mq" ]; then
	for q in "$s"/mq/*; do
		printf '  mq/%s: cpu_list=%s nr_tags=%s\n' "$(basename "$q")" \
			"$(cat "$q/cpu_list")" "$(cat "$q/nr_tags")"
	done
fi
set -- $(cat "$s/stat")
echo "  stat: reads=$1 read_sectors=$3 writes=$5 write_sectors=$7" \
	"discards=${12:-0} flushes=${16:-0}"
blockdev --getsize64 --getss --getpbsz --getra "/dev/$d" |
	paste -sd' ' | sed 's/^/  blockdev: size64 ss pbsz ra = /'
