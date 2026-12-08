// SPDX-License-Identifier: BSD-3-Clause
/*
 * uio_edu.c - a user-space driver for the QEMU edu PCI device, on top of
 * uio_pci_generic: the BAR is mmap()ed through sysfs (resource0), the
 * interrupt (INTx only with uio_pci_generic) is waited for on /dev/uioN.
 * uio_pci_generic masks INTx in the PCI command register when it fires
 * (pci_check_and_mask_intx(): sets INTx Disable, bit 10 of the command
 * register). uio_pci_generic has no irqcontrol(), so a write to /dev/uioN
 * fails with ENOSYS: user space unmasks by clearing that bit itself through
 * the config space file (Documentation/driver-api/uio-howto.rst).
 *
 *   uio_edu 0000:00:03.0 /dev/uio0
 */
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

#define REG(off) (*(volatile uint32_t *)(bar + (off)))

/* Clear PCI_COMMAND_INTX_DISABLE (byte 5, bit 2) in config space. */
static void unmask_intx(int cfd)
{
	uint8_t b;

	if (pread(cfd, &b, 1, 5) != 1)
		perror("read config");
	b &= ~0x04;
	if (pwrite(cfd, &b, 1, 5) != 1)
		perror("write config");
}

int main(int argc, char **argv)
{
	char path[128];
	volatile uint8_t *bar;
	uint32_t n, count, one = 1, expect = 1;
	struct pollfd pfd;
	int bfd, ufd, cfd, fails = 0;

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (argc < 3) {
		fprintf(stderr, "usage: %s BDF /dev/uioN\n", argv[0]);
		return 2;
	}
	snprintf(path, sizeof(path), "/sys/bus/pci/devices/%s/resource0", argv[1]);
	bfd = open(path, O_RDWR | O_SYNC);
	snprintf(path, sizeof(path), "/sys/bus/pci/devices/%s/config", argv[1]);
	cfd = open(path, O_RDWR);
	ufd = open(argv[2], O_RDWR);
	if (bfd < 0 || cfd < 0 || ufd < 0) {
		perror("open");
		return 1;
	}
	bar = mmap(NULL, 1 << 20, PROT_READ | PROT_WRITE, MAP_SHARED, bfd, 0);
	if (bar == MAP_FAILED) {
		perror("mmap resource0");
		return 1;
	}
	printf("edu ID register: 0x%08x\n", REG(0x00));
	REG(0x04) = 0xcafe0000;
	printf("liveness: wrote 0xcafe0000, read 0x%08x\n", REG(0x04));
	if (write(ufd, &one, 4) < 0)
		perror("write(/dev/uioN, 1)");

	for (n = 1; n <= 10; n++) {
		expect *= n;
		/* Unmask INTx, start a factorial with interrupt. */
		unmask_intx(cfd);
		REG(0x20) = 0x80;
		REG(0x08) = n;
		pfd.fd = ufd;
		pfd.events = POLLIN;
		if (poll(&pfd, 1, 1000) != 1 || read(ufd, &count, 4) != 4) {
			printf("%u!: no interrupt\n", n);
			fails++;
			continue;
		}
		/* Acknowledge in the device, or the line stays asserted. */
		REG(0x64) = REG(0x24);
		if (n == 5 || n == 10)
			printf("%u! = %u (interrupt #%u)\n", n, REG(0x08), count);
		if (REG(0x08) != expect)
			fails++;
	}
	munmap((void *)bar, 1 << 20);
	close(bfd);
	close(cfd);
	close(ufd);
	printf("%s\n", fails ? "FAIL" : "PASS");
	return fails ? 1 : 0;
}
