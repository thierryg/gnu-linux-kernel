<!-- SPDX-License-Identifier: BSD-3-Clause -->
# 33-mtd: raw flash (MTD) driver

`sdkmtd.c` is a NOR-like flash in RAM on a faux device: `struct mtd_info` geometry
(erasesize 64 KiB, writesize 1), `_read`/`_write` (NOR rule: `new = old & data`)/`_erase`,
static partitions (`boot` read-only, `data`) registered with `mtd_device_register()`, and a
per-block erase counter in sysfs. `user/mtd_nor_test.c` uses the `/dev/mtdN` ioctls;
`test.sh` uses mtd-utils (`flash_erase`, `mtd_debug`), mtdblock and UBI (`ubiattach`,
`ubimkvol`, `ubiupdatevol`).

For a real chip, first look for a framework: SPI NOR (`spi-nor`, just a DT node), CFI
parallel NOR (`physmap`), raw NAND (`nand_controller` + ECC engine), SPI NAND. Write a bare
`mtd_info` driver only for unusual memories (FPGA-backed, MRAM, emulators).
