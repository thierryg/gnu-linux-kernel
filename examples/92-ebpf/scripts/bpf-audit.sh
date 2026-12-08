#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# bpf-audit.sh - inventory of the BPF objects loaded in the kernel: who loaded what,
# where it is attached, how much CPU it uses. Enables bpf_stats for a few seconds to
# get run_cnt/run_time_ns (the accounting costs a little, so it is off by default).
#   bpf-audit.sh [SECONDS]
set -u
secs=${1:-2}
old=$(cat /proc/sys/kernel/bpf_stats_enabled)
echo 1 > /proc/sys/kernel/bpf_stats_enabled	# also possible: BPF_ENABLE_STATS fd
sleep "$secs"
bpftool -j prog show > /tmp/progs.json
bpftool -j link show > /tmp/links.json
bpftool -j map show > /tmp/maps.json
echo "$old" > /proc/sys/kernel/bpf_stats_enabled
python3 - "$secs" <<'PY'
import json, sys
secs = float(sys.argv[1])
progs = json.load(open('/tmp/progs.json'))
links = json.load(open('/tmp/links.json'))
maps = json.load(open('/tmp/maps.json'))
att = {}
for l in links:
    where = l.get('ifname') or l.get('attach_type') or l.get('tp_name') or l.get('type')
    att.setdefault(l['prog_id'], []).append(f"link{l['id']}:{where}")
print(f"{'ID':>4} {'TYPE':<14} {'NAME':<16} {'OWNER':<14} {'XLATED':>6} {'JITED':>6} "
      f"{'RUNS':>8} {'NS/RUN':>7} {'CPU%':>6}  ATTACHED")
for p in progs:
    owner = ','.join(f"{x['comm']}({x['pid']})" for x in p.get('pids', [])) or '-'
    cnt, ns = p.get('run_cnt', 0), p.get('run_time_ns', 0)
    print(f"{p['id']:>4} {p['type']:<14} {p.get('name','-'):<16} {owner[:14]:<14} "
          f"{p.get('bytes_xlated',0):>6} {p.get('bytes_jited',0):>6} {cnt:>8} "
          f"{(ns // cnt) if cnt else 0:>7} {100.0 * ns / (secs * 1e9):>6.2f}  "
          f"{' '.join(att.get(p['id'], ['-']))}")
print(f"\n{len(maps)} maps:")
for m in maps:
    print(f"  {m['id']:>4} {m['type']:<14} {m.get('name','-'):<16} "
          f"key {m.get('bytes_key',0)}B value {m.get('bytes_value',0)}B "
          f"max {m.get('max_entries',0)} memlock {m.get('bytes_memlock',0)}B")
PY
