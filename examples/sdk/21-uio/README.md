<!-- SPDX-License-Identifier: BSD-3-Clause -->
# 21-uio: user-space drivers with UIO

- `sdkuio.c`: the kernel stub of a UIO driver on a faux device (6.14+): two memory regions
  (`UIO_MEM_LOGICAL` page, `UIO_MEM_VIRTUAL` buffer), a custom interrupt
  (`uio_event_notify()`), `irqcontrol()` for mask/unmask from user space.
  `user/uio_sdk_test.c` is its user-space driver (mmap at `N * PAGE_SIZE`, write 1 then
  poll/read).
- `uio_pci_generic` + `user/uio_edu.c`: a PCI device driven entirely from user space (BAR
  through `/sys/bus/pci/devices/BDF/resource0`, INTx events through `/dev/uioN`, unmasked by clearing INTx Disable in config space).

UIO has no DMA isolation: for DMA-capable devices use VFIO (22-vfio). For a real device:
`UIO_MEM_PHYS` with the BAR/MMIO physical address, a real IRQ and a handler that masks the
device's interrupt; `uio_pdrv_genirq` does this from a device-tree node without any code.
