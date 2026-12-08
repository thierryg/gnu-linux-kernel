// SPDX-License-Identifier: BSD-3-Clause
/*
 * vfio_edu.c - a user-space driver for the QEMU edu PCI device on VFIO
 * (the legacy container/group interface, Documentation/driver-api/vfio.rst):
 *
 *   container (/dev/vfio/vfio)  <- group (/dev/vfio/N or noiommu-N)
 *                               -> device fd (VFIO_GROUP_GET_DEVICE_FD)
 *
 * With an IOMMU (type1): user memory is mapped into the device's I/O address
 * space with VFIO_IOMMU_MAP_DMA, and the device DMAs to/from it, isolated by
 * the IOMMU. Without (no-IOMMU mode): MMIO and interrupts only; DMA would
 * need physical addresses, which is exactly what makes that mode unsafe.
 *
 * Shown: BAR0 mmap through the device fd, config space access (bus master),
 * MSI routed to an eventfd (VFIO_DEVICE_SET_IRQS), interrupt-driven
 * factorials, DMA both ways (type1), device reset.
 *
 *   vfio_edu 0000:00:03.0
 */
#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <linux/pci_regs.h>
#include <linux/vfio.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define IOVA		0x100000ULL	/* below the edu's 28-bit DMA limit */
#define DMA_SIZE	0x10000
#define EDU_BUF		0x40000

static volatile uint8_t *bar;
static int fails;

#define REG32(o)	(*(volatile uint32_t *)(bar + (o)))
#define REG64(o)	(*(volatile uint64_t *)(bar + (o)))
#define CHECK(c) do { if (!(c)) { printf("FAILED: %s (line %d): %s\n", #c, __LINE__, \
			strerror(errno)); fails++; } } while (0)

static int wait_irq(int efd)
{
	struct pollfd p = { .fd = efd, .events = POLLIN };
	uint64_t n;

	if (poll(&p, 1, 1000) != 1 || read(efd, &n, 8) != 8)
		return -1;
	REG32(0x64) = REG32(0x24);	/* acknowledge in the device */
	return (int)n;
}

static int edu_dma(int efd, uint64_t src, uint64_t dst, uint32_t len, int to_ram)
{
	REG64(0x80) = src;
	REG64(0x88) = dst;
	REG64(0x90) = len;
	REG64(0x98) = 1 | (to_ram ? 2 : 0) | 4;
	return wait_irq(efd);
}

int main(int argc, char **argv)
{
	struct vfio_group_status gs = { .argsz = sizeof(gs) };
	struct vfio_device_info di = { .argsz = sizeof(di) };
	struct vfio_region_info ri = { .argsz = sizeof(ri) };
	struct vfio_region_info ci = { .argsz = sizeof(ci) };
	struct vfio_irq_info ii = { .argsz = sizeof(ii) };
	char path[256], link[256], gpath[64], *grp;
	int container, group, dev, efd, noiommu, n;
	uint32_t i, f, expect = 1;
	uint16_t cmd;
	uint8_t *mem;
	ssize_t len;

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (argc < 2) {
		fprintf(stderr, "usage: %s BDF\n", argv[0]);
		return 2;
	}
	/* 1. The IOMMU group of the device. */
	snprintf(path, sizeof(path), "/sys/bus/pci/devices/%s/iommu_group", argv[1]);
	len = readlink(path, link, sizeof(link) - 1);
	if (len < 0) {
		perror(path);
		return 1;
	}
	link[len] = 0;
	grp = basename(link);
	snprintf(gpath, sizeof(gpath), "/dev/vfio/%s", grp);
	noiommu = access(gpath, F_OK) != 0;
	if (noiommu)
		snprintf(gpath, sizeof(gpath), "/dev/vfio/noiommu-%s", grp);
	printf("device %s, IOMMU group %s, %s\n", argv[1], grp, gpath);

	/* 2. Container + group. */
	container = open("/dev/vfio/vfio", O_RDWR);
	group = open(gpath, O_RDWR);
	if (container < 0 || group < 0) {
		perror("open vfio");
		return 1;
	}
	printf("VFIO API version %d, type1v2 %s, no-IOMMU %s\n",
	       ioctl(container, VFIO_GET_API_VERSION),
	       ioctl(container, VFIO_CHECK_EXTENSION, VFIO_TYPE1v2_IOMMU) ? "yes" : "no",
	       ioctl(container, VFIO_CHECK_EXTENSION, VFIO_NOIOMMU_IOMMU) ? "yes" : "no");
	CHECK(ioctl(group, VFIO_GROUP_GET_STATUS, &gs) == 0);
	if (!(gs.flags & VFIO_GROUP_FLAGS_VIABLE)) {
		printf("group not viable: bind every device of the group to vfio-pci\n");
		return 1;
	}
	CHECK(ioctl(group, VFIO_GROUP_SET_CONTAINER, &container) == 0);
	CHECK(ioctl(container, VFIO_SET_IOMMU,
		    noiommu ? VFIO_NOIOMMU_IOMMU : VFIO_TYPE1v2_IOMMU) == 0);

	/* 3. DMA mapping: user memory at IOVA 0x100000 (type1 only). */
	mem = mmap(NULL, DMA_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (!noiommu) {
		struct vfio_iommu_type1_dma_map map = {
			.argsz = sizeof(map),
			.flags = VFIO_DMA_MAP_FLAG_READ | VFIO_DMA_MAP_FLAG_WRITE,
			.vaddr = (uintptr_t)mem,
			.iova = IOVA,
			.size = DMA_SIZE,
		};

		CHECK(ioctl(container, VFIO_IOMMU_MAP_DMA, &map) == 0);
		printf("mapped %d KiB of user memory at IOVA 0x%llx (pages pinned)\n",
		       DMA_SIZE / 1024, IOVA);
	}

	/* 4. The device: regions, IRQs, BAR0 mmap. */
	dev = ioctl(group, VFIO_GROUP_GET_DEVICE_FD, argv[1]);
	if (dev < 0) {
		perror("VFIO_GROUP_GET_DEVICE_FD");
		return 1;
	}
	CHECK(ioctl(dev, VFIO_DEVICE_GET_INFO, &di) == 0);
	printf("device: %u regions, %u irq types, flags%s%s\n", di.num_regions, di.num_irqs,
	       di.flags & VFIO_DEVICE_FLAGS_PCI ? " PCI" : "",
	       di.flags & VFIO_DEVICE_FLAGS_RESET ? " RESET" : "");
	ri.index = VFIO_PCI_BAR0_REGION_INDEX;
	CHECK(ioctl(dev, VFIO_DEVICE_GET_REGION_INFO, &ri) == 0);
	printf("BAR0: size 0x%llx, offset 0x%llx, flags%s%s%s\n",
	       (unsigned long long)ri.size, (unsigned long long)ri.offset,
	       ri.flags & VFIO_REGION_INFO_FLAG_READ ? " read" : "",
	       ri.flags & VFIO_REGION_INFO_FLAG_WRITE ? " write" : "",
	       ri.flags & VFIO_REGION_INFO_FLAG_MMAP ? " mmap" : "");
	bar = mmap(NULL, ri.size, PROT_READ | PROT_WRITE, MAP_SHARED, dev, ri.offset);
	if (bar == MAP_FAILED) {
		perror("mmap BAR0");
		return 1;
	}
	printf("edu ID 0x%08x\n", REG32(0));

	/* Config space is a region too: enable bus mastering for DMA. */
	ci.index = VFIO_PCI_CONFIG_REGION_INDEX;
	CHECK(ioctl(dev, VFIO_DEVICE_GET_REGION_INFO, &ci) == 0);
	CHECK(pread(dev, &cmd, 2, ci.offset + PCI_COMMAND) == 2);
	cmd |= PCI_COMMAND_MASTER;
	CHECK(pwrite(dev, &cmd, 2, ci.offset + PCI_COMMAND) == 2);

	/* 5. MSI -> eventfd. */
	ii.index = VFIO_PCI_MSI_IRQ_INDEX;
	CHECK(ioctl(dev, VFIO_DEVICE_GET_IRQ_INFO, &ii) == 0);
	printf("MSI: %u vector(s)\n", ii.count);
	efd = eventfd(0, 0);
	{
		char b[sizeof(struct vfio_irq_set) + sizeof(int)];
		struct vfio_irq_set *s = (struct vfio_irq_set *)b;

		s->argsz = sizeof(b);
		s->flags = VFIO_IRQ_SET_DATA_EVENTFD | VFIO_IRQ_SET_ACTION_TRIGGER;
		s->index = VFIO_PCI_MSI_IRQ_INDEX;
		s->start = 0;
		s->count = 1;
		memcpy(s->data, &efd, sizeof(int));
		CHECK(ioctl(dev, VFIO_DEVICE_SET_IRQS, s) == 0);
	}

	/* 6. Interrupt-driven factorials. */
	for (i = 1; i <= 12; i++) {
		expect *= i;
		REG32(0x20) = 0x80;
		REG32(0x08) = i;
		n = wait_irq(efd);
		f = REG32(0x08);
		if (i == 6 || i == 12)
			printf("%u! = %u (eventfd count %d)\n", i, f, n);
		CHECK(n == 1 && f == expect);
	}

	/* 7. DMA through the IOMMU: RAM -> device buffer -> RAM. */
	if (!noiommu) {
		for (i = 0; i < 4096; i++)
			mem[i] = (uint8_t)(i ^ 0x5a);
		CHECK(edu_dma(efd, IOVA, EDU_BUF, 4096, 0) == 1);
		CHECK(edu_dma(efd, EDU_BUF, IOVA + 0x8000, 4096, 1) == 1);
		CHECK(memcmp(mem, mem + 0x8000, 4096) == 0);
		printf("DMA user memory -> device -> user memory (IOVA 0x%llx -> 0x%llx): %s\n",
		       IOVA, IOVA + 0x8000, memcmp(mem, mem + 0x8000, 4096) ? "MISMATCH" : "ok");
		/* An IOVA that is not mapped: the IOMMU blocks the access (DMAR fault). */
		mem[0x8000] = 0;
		edu_dma(efd, EDU_BUF, 0x7000000, 16, 1);
		printf("DMA to unmapped IOVA 0x7000000: blocked by the IOMMU (see dmesg)\n");
	} else {
		printf("no-IOMMU mode: DMA skipped (no isolation, physical addresses needed)\n");
	}

	/* 8. Reset the function, as a driver does on close or after an error. */
	if (di.flags & VFIO_DEVICE_FLAGS_RESET)
		CHECK(ioctl(dev, VFIO_DEVICE_RESET) == 0);
	munmap((void *)bar, ri.size);
	close(dev);
	close(group);
	close(container);
	printf("%s\n", fails ? "FAIL" : "PASS");
	return fails ? 1 : 0;
}
