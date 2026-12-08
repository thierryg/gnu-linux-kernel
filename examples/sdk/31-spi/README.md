<!-- SPDX-License-Identifier: BSD-3-Clause -->
# 31-spi: SPI controller + SPI client with regmap + spidev

- `sdkspi_ctrl.c`: a controller (`devm_spi_alloc_host()`, `set_cs`, `transfer_one`,
  `devm_spi_register_controller()`) whose chip selects lead to emulated register chips
  (R/W bit + 7-bit address, auto-increment); it declares two devices with
  `spi_new_device()` as board code would.
- `sdkspi_dev.c`: the client driver on CS0 with `devm_regmap_init_spi()`
  (`read_flag_mask = 0x80`), sysfs `who_am_i` and a 32-bit `value` (bulk access).
- `user/spidev_test.c`: CS1 bound to `spidev` with `driver_override`, accessed with
  `SPI_IOC_MESSAGE`.

For real hardware: in the controller, program the shift register and FIFO in
`transfer_one()` (return 1 and call `spi_finalize_current_transfer()` from the IRQ), add
`can_dma()` for DMA; the client only needs its DT node (`reg` = chip select,
`spi-max-frequency`, `spi-cpol/spi-cpha`).
