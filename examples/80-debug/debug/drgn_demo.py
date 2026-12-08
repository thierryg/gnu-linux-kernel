# SPDX-License-Identifier: BSD-3-Clause
# drgn_demo.py - inspect a kernel (live /proc/kcore or a vmcore) with drgn.
#   drgn -k -s /opt/linux/vmlinux drgn_demo.py [PID]       (live, as root)
#   drgn -c vmcore -s /opt/linux/vmlinux drgn_demo.py [PID] (crash dump)
# Prints a few kernel variables, the modules, the tasks, the stack of PID,
# and walks a module's private list (memdebug_demo's "kept" objects).
import sys
from drgn.helpers.linux.pid import for_each_task
from drgn.helpers.linux.module import for_each_module
from drgn.helpers.linux.sched import task_state_to_char
from drgn.helpers.linux.pid import find_task
from drgn.helpers.linux.list import list_for_each_entry

print("release :", prog["init_uts_ns"].name.release.string_().decode())
print("jiffies :", int(prog["jiffies"]))
print("modules :", [m.name.string_().decode() for m in for_each_module(prog)])
tasks = list(for_each_task(prog))
print("tasks   :", len(tasks))
for t in tasks:
    comm = t.comm.string_().decode()
    if comm in ("sleep", "tev_demo", "kthreadd"):
        print(f"  pid {int(t.pid):5} {task_state_to_char(t)} {comm}")
pid = int(sys.argv[1]) if len(sys.argv) > 1 else 1
print(f"stack of pid {pid}:")
print(prog.stack_trace(find_task(prog, pid)))

# A module's static data: needs the module's debug info (-s module.ko)
try:
    kept = prog.object("kept", filename="memdebug_demo.c")
    objs = list(list_for_each_entry("struct md_obj", kept.address_of_(), "node"))
    print(f"memdebug_demo: {len(objs)} kept objects, seq of the first 5:",
          [int(o.seq) for o in objs[:5]])
except (LookupError, ValueError) as e:
    print("memdebug_demo not inspected:", e)

# The three largest slab caches by active bytes
from drgn.helpers.linux.slab import for_each_slab_cache, slab_cache_usage
caches = sorted(((slab_cache_usage(c).active_objs * int(c.object_size),
                  c.name.string_().decode()) for c in for_each_slab_cache(prog)),
                reverse=True)
for size, name in caches[:3]:
    print(f"slab {name:24} {size // 1024:8} KiB")
