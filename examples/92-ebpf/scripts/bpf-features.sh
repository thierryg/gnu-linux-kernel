#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# bpf-features.sh - what does this kernel support? Summary of "bpftool feature probe":
# program types, map types, number of helpers per program type, a few key helpers.
set -u
bpftool -j feature probe kernel > /tmp/feat.json 2>/dev/null
python3 - <<'PY'
import json
f = json.load(open('/tmp/feat.json'))
pt = f['program_types']; mt = f['map_types']; h = f['helpers']
def short(k):
    return k.replace('have_', '').replace('_prog_type', '').replace('_map_type', '')
yes = lambda d: sorted(short(k) for k, v in d.items() if v)
no = lambda d: sorted(short(k) for k, v in d.items() if not v)
print(f"program types: {len(yes(pt))} supported, "
      f"missing: {', '.join(no(pt)) or '-'}")
print(f"map types: {len(yes(mt))} supported, missing: {', '.join(no(mt)) or '-'}")
for k in ('kprobe', 'tracing', 'xdp', 'sched_cls', 'cgroup_skb', 'lsm',
          'struct_ops', 'syscall'):
    lst = h.get(f'{k}_available_helpers', [])
    print(f"  helpers usable from {k:<11}: {len(lst)}")
want = ['bpf_ringbuf_output', 'bpf_loop', 'bpf_for_each_map_elem', 'bpf_timer_init',
        'bpf_send_signal', 'bpf_probe_write_user', 'bpf_override_return',
        'bpf_get_stackid']
tr = set(h.get('kprobe_available_helpers', []))
print("kprobe helpers check: "
      + ' '.join(f"{w}={'y' if w in tr else 'n'}" for w in want))
misc = f.get('misc', {})
print("misc: " + ' '.join(f"{short(k)}={'y' if v else 'n'}"
                          for k, v in misc.items()))
PY
