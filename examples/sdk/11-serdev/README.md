<!-- SPDX-License-Identifier: BSD-3-Clause -->
# 11-serdev: a device on a UART, driven by the kernel (serdev)

`sdkserdev.c` is a serdev client: `devm_serdev_device_open()`, baud rate from
`current-speed`, `serdev_device_write()`, a `receive_buf()` line assembler, a sysfs `query`
file. `sdkserdev_dt.c` adds the device-tree nodes a board would have (a 10-uart port with a
`sensor` child) through an `of_changeset` on the empty x86 DT root, so the port becomes the
serdev controller `serial0` (and loses its `/dev/ttySDK1`). `user/serdev_sim.c` plays the
sensor on the other end of the null-modem cable (`/dev/ttySDK0`).

For real hardware: put the child node under the real UART node in the board's DT (or the
`UartSerialBusV2` resource in ACPI); add GPIOs (reset, wake) and regulators with `devm_`
getters; see `drivers/bluetooth/hci_serdev.c`, `drivers/gnss/serial.c`.
