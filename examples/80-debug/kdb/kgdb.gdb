# kgdb.gdb - gdb on the kernel's own stub (kgdboc) through the serial port.
# SPDX-License-Identifier: BSD-3-Clause
set pagination off
set confirm off
set auto-load python-scripts off
file /opt/linux/vmlinux
set serial baud 115200
target remote | socat - UNIX-CONNECT:/tmp/kdb.sock
pipe info threads | head -6
bt 6
p jiffies_64
p init_task.comm
detach
