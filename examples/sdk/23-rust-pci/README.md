<!-- SPDX-License-Identifier: BSD-3-Clause -->
# 23-rust-pci: PCI driver in Rust (QEMU edu)

`sdk_rust_pci.rs` binds the edu device with the 7.3 kernel crate: `pci::Driver` with an ID
table (by class code, since `pci::Vendor` has no entry for QEMU's 0x1234), a typed BAR
(`pci::Bar<'bound, 0x100>`, offsets checked at build time, 64-bit accesses refused because
the BAR is only 4-byte aligned), a 28-bit DMA mask and a `dma::Coherent<[u8]>` buffer for a
DMA round trip, factorials, `unbind()` and `Drop`. No error-unwinding code: everything
acquired in `probe()` is released by `Drop` in reverse order.

For real hardware: the same structure; add interrupts with `pdev.alloc_irq_vectors()` +
`irq::Registration`, and a user interface through the Rust misc device or a subsystem
abstraction (DRM, net, block). Read `samples/rust/rust_driver_pci.rs` and the nova driver.
