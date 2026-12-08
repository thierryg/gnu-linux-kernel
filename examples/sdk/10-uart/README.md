<!-- SPDX-License-Identifier: BSD-3-Clause -->
# 10-uart: UART driver on serial_core

`sdkuart.c` registers a `uart_driver` (`/dev/ttySDKn`, dynamic major) and one `uart_port` per
platform device. Ports are paired by a virtual null-modem cable (TX/RX, RTS/CTS, DTR/DSR+DCD)
or looped back (`loopback=1`); an hrtimer moves `baud/10` characters per second, delivers
breaks and framing errors. `user/sdkuart_test.c` exercises termios, modem lines,
`TIOCMIWAIT`, CRTSCTS flow control, `tcsendbreak()` and `TIOCGICOUNT`.

For real hardware: map the registers in probe (`devm_platform_ioremap_resource()`), set
`port->membase/mapbase/irq/uartclk` (from a clock: `devm_clk_get_enabled()`), request the IRQ
in `startup()`, move bytes from the IRQ handler (`uart_port_tx()` for TX, `uart_insert_char()`
+ `tty_flip_buffer_push()` for RX), add a `struct console` for a boot console, and request a
`PORT_*` number upstream. First check whether `8250_dw`/`8250_of` already drives your 16550.
