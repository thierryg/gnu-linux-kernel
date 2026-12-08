<!-- SPDX-License-Identifier: BSD-3-Clause -->
# 20-pci-edu: PCI driver template (QEMU edu device)

`sdkedu.c` drives QEMU's `edu` device (two functions of one multi-function slot, see
`qemu.opts`): `pcim_*` managed enable and BAR mapping, ID/liveness check, 28-bit DMA mask,
`pci_alloc_irq_vectors()` (MSI-X > MSI > INTx), coherent DMA (`dma_alloc_coherent()` +
`dma_mmap_coherent()`) and streaming DMA (`dma_map_single()`), a misc device per function
with `read/write/mmap/ioctl`, kref-based lifetime across unbind, runtime PM with
autosuspend, sysfs attributes and PCI error-recovery callbacks.

For a real device: change the ID table (`PCI_VDEVICE()`, class matches), the register map
and the DMA mask; use several vectors (`pci_alloc_irq_vectors(pdev, 1, n, PCI_IRQ_MSIX |
PCI_IRQ_AFFINITY)`) for multi-queue hardware; replace the misc device by the right
subsystem (netdev, block, DRM...) when one exists.
