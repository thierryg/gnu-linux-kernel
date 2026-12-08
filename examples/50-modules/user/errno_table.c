// SPDX-License-Identifier: BSD-3-Clause
/*
 * errno_table.c - the errno values of the slide, with their number on this
 * ABI, and how a kernel "return -EACCES;" reaches user space: the syscall
 * returns -1 and the C library stores 13 in errno.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define E(x) { #x, x }
static const struct { const char *name; int val; } tab[] = {
	E(EPERM), E(ENOENT), E(EINTR), E(EIO), E(ENXIO), E(E2BIG), E(EBADF),
	E(EAGAIN), E(EWOULDBLOCK), E(ENOMEM), E(EACCES), E(EFAULT), E(EBUSY),
	E(EEXIST), E(ENODEV), E(EINVAL), E(ENOSPC), E(ENOTTY), E(EFBIG),
	E(ERANGE), E(ENOSYS), E(EBADMSG), E(EMSGSIZE), E(EOPNOTSUPP),
	E(EAFNOSUPPORT), E(EADDRINUSE), E(EADDRNOTAVAIL), E(EALREADY),
	E(ETIMEDOUT),
};

int main(void)
{
	unsigned int i;
	int fd;

	for (i = 0; i < sizeof(tab) / sizeof(tab[0]); i++)
		printf("%-14s %3d  %s\n", tab[i].name, tab[i].val,
		       strerror(tab[i].val));

	/* A kernel error code seen from user space */
	fd = open("/proc/sys/kernel/tainted", O_WRONLY | O_TRUNC);
	if (fd >= 0 && write(fd, "x", 1) < 0)
		printf("write(\"x\") to /proc/sys/kernel/tainted: -1, errno=%d (%s)\n",
		       errno, strerror(errno));
	if (fd >= 0)
		close(fd);
	return 0;
}
