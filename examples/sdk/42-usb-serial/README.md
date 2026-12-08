<!-- SPDX-License-Identifier: BSD-3-Clause -->
# 42-usb-serial: USB-to-serial driver (usb-serial core)

`sdkserial.c` is a `usb_serial_driver`: the usb-serial core binds the
interface, allocates the URBs and creates `/dev/ttyUSBn`; the driver adds
per-device and per-port data, termios (`set_termios`, `init_termios`),
modem lines (`dtr_rts`, `tiocmget/tiocmset`), receive decoding
(`process_read_urb`), PM, and a sysfs file on the port. In the lab it drives
the configfs `gser` gadget function (1209:0002) on dummy_hcd, whose other
end is `/dev/ttyGS0`. `user/sdkserial_xfer.c` is a termios test of both ends.

Real hardware: add the adapter's VID:PID with `.driver_info =
SDKSERIAL_HAS_LINE_CTRL`, replace the vendor requests by the chip's
(see cp210x.c, ch341.c, pl2303.c, ftdi_sio.c), decode its status bytes in
`process_read_urb()`, and read CTS/DSR/RI/CD from its interrupt endpoint
(`read_int_callback`).
