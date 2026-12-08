<!-- SPDX-License-Identifier: BSD-3-Clause -->
# 22-vfio: user-space PCI driver on VFIO

`user/vfio_edu.c` drives the QEMU edu device through `vfio-pci` (container/group API):
BAR0 `mmap()` through the device fd, config space writes (bus master), MSI delivered to an
eventfd with `VFIO_DEVICE_SET_IRQS`, interrupt-driven factorials, DMA to and from pinned
user memory mapped at an IOVA with `VFIO_IOMMU_MAP_DMA` (type1), `VFIO_DEVICE_RESET`.

`vms` boots twice: q35 + `intel-iommu` (real isolation: a DMA to an unmapped IOVA is
blocked and logged as a DMAR fault) and no IOMMU (`vfio.enable_unsafe_noiommu_mode=1`,
`/dev/vfio/noiommu-N`, no DMA, kernel tainted). Bind with `driver_override`. For a real
device the same program works unchanged once the device and every device of its IOMMU
group are bound to vfio-pci; DPDK and SPDK are built on exactly these calls. The newer
interface (6.6+) opens `/dev/vfio/devices/vfioN` and binds it to an iommufd instead.
