# gdbstub.gdb - debug the running lab kernel through QEMU's gdbstub
# (vng --debug: -gdb tcp:localhost:1234 and nokaslr). Run in batch mode:
#   gdb -q -batch -x gdbstub.gdb
# SPDX-License-Identifier: BSD-3-Clause
set pagination off
set confirm off
set print pretty on
set python print-stack full
add-auto-load-safe-path /opt/linux
file /opt/linux/vmlinux
target remote localhost:1234
source /opt/linux/vmlinux-gdb.py
# Work around a 7.3 lx-dmesg bug with GDB >= 15: an empty log record makes
# it call read_memory(count=0), which newer GDB rejects (ValueError).
python
import linux.utils as u
_orig_read = u.read_memoryview
u.read_memoryview = lambda inf, a, n: memoryview(b"") if n == 0 else _orig_read(inf, a, n)
end
lx-version
lx-cmdline
pipe lx-dmesg | tail -3
lx-lsmod
lx-symbols /work/examples/80-debug/tev_demo
p jiffies_64
p init_uts_ns.name
p $lx_current().comm
pipe lx-ps | head -5
hbreak tev_work
continue
bt
p seq
finish
delete
hbreak do_sys_openat2
continue
p $lx_current().comm
p filename
x/s filename
p *how
delete
detach
