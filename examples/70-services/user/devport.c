// SPDX-License-Identifier: BSD-3-Clause
/*
 * devport.c - hardware access from user space, and its limits:
 *   1. ioperm() + inl()/outl(): direct port I/O (x86 only, CAP_SYS_RAWIO);
 *   2. /dev/port: the same through read()/write() at offset = port number;
 *   3. /dev/mem: physical memory; CONFIG_STRICT_DEVMEM allows MMIO ranges
 *      but refuses ordinary RAM, and kernel lockdown refuses everything.
 *      MMIO must be mmap()ed: read() goes through a fault-checked kernel
 *      copy that refuses device memory (EFAULT).
 * Targets: QEMU pc-testdev latch at port 0xe0, HPET registers at 0xfed00000.
 */
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <sys/io.h>
#include <sys/mman.h>
#include <unistd.h>

static void devmem_read(off_t addr, const char *what)
{
	uint64_t v = 0;
	int fd = open("/dev/mem", O_RDONLY);
	ssize_t n;

	if (fd < 0) {
		printf("/dev/mem: open: %s\n", strerror(errno));
		return;
	}
	n = pread(fd, &v, sizeof(v), addr);
	if (n == sizeof(v))
		printf("/dev/mem read @%#llx (%s): %#018" PRIx64 "\n",
		       (unsigned long long)addr, what, v);
	else
		printf("/dev/mem read @%#llx (%s): %s\n", (unsigned long long)addr,
		       what, n < 0 ? strerror(errno) : "short read");
	close(fd);
}

static void devmem_mmap(off_t addr, const char *what)
{
	int fd = open("/dev/mem", O_RDONLY | O_SYNC);	/* O_SYNC: uncached */
	volatile uint32_t *p;

	if (fd < 0) {
		printf("/dev/mem: open: %s\n", strerror(errno));
		return;
	}
	p = mmap(NULL, 4096, PROT_READ, MAP_SHARED, fd, addr);
	if (p == MAP_FAILED) {
		printf("/dev/mem mmap @%#llx (%s): %s\n", (unsigned long long)addr,
		       what, strerror(errno));
	} else {
		/* two 32-bit loads, like readl(): the HPET ID register */
		printf("/dev/mem mmap @%#llx (%s): %#010x%08x\n",
		       (unsigned long long)addr, what, p[1], p[0]);
		munmap((void *)p, 4096);
	}
	close(fd);
}

int main(void)
{
	uint32_t v;
	int fd;

	if (ioperm(0xe0, 4, 1)) {	/* sets bits in the TSS I/O bitmap */
		perror("ioperm");
		return 1;
	}
	outl(0x600dcafe, 0xe0);
	printf("ioperm+inl(0xe0)      = %#x\n", inl(0xe0));

	fd = open("/dev/port", O_RDWR);
	if (fd < 0) {
		perror("/dev/port");
		return 1;
	}
	v = 0;
	if (pread(fd, &v, 4, 0xe0) == 4)	/* 4 byte-wide inb() calls */
		printf("/dev/port pread(0xe0) = %#x\n", v);
	close(fd);

	devmem_read(0xfed00000, "HPET, MMIO");
	devmem_mmap(0xfed00000, "HPET, MMIO");
	devmem_read(0x01000000, "RAM at 16 MiB");
	devmem_mmap(0x01000000, "RAM at 16 MiB");
	return 0;
}
