<!-- SPDX-License-Identifier: BSD-3-Clause -->
# 12-parport: parallel-port client driver

`sdkpp.c` is a parport client (`parport_driver` with `match_port`/`detach`,
`parport_register_dev_model()`): `/dev/sdkpp` writes bytes on the data lines latched by a
STROBE pulse (bit-banged Centronics), claiming/releasing the port around each write and
yielding on long writes; sysfs shows the status lines. `user/ppdev_test.c` does the same
from user space through ppdev. QEMU's `isa-parallel` device (see `qemu.opts`) writes the
strobed bytes to a file, so the test checks what really reached the port.

Real uses today: legacy instruments, CNC/LCD bit-banging, JTAG cables. For a real printer,
`lp` already exists; for a device with an interrupt on ACK, set `cb.irq_func` and call
`port->ops->enable_irq()`.
