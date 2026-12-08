// SPDX-License-Identifier: BSD-3-Clause
/*
 * kver.c - the three version numbers a program can see:
 *   - the running kernel, from uname(2) (utsname.release, e.g. "7.3.8"),
 *   - the kernel headers it was compiled with, LINUX_VERSION_CODE from
 *     <linux/version.h> (KERNEL_VERSION(a, b, c) = a << 16 | b << 8 | min(c, 255)),
 *   - the C library it runs with (gnu_get_libc_version()).
 * They are independent: user space must test features (ENOSYS, EINVAL),
 * not version numbers.
 */
#include <stdio.h>
#include <stdlib.h>
#include <sys/utsname.h>
#include <gnu/libc-version.h>
#include <linux/version.h>

int main(void)
{
	struct utsname u;
	unsigned int a = 0, b = 0, c = 0;
	char extra[65] = "";

	if (uname(&u) != 0) {
		perror("uname");
		return EXIT_FAILURE;
	}
	/* release = MAJOR.MINOR[.SUBLEVEL][EXTRAVERSION][LOCALVERSION] */
	if (sscanf(u.release, "%u.%u.%u%64s", &a, &b, &c, extra) < 3)
		sscanf(u.release, "%u.%u%64s", &a, &b, extra);
	printf("uname: sysname=%s release=%s machine=%s\n", u.sysname, u.release,
	       u.machine);
	printf("       version=%s\n", u.version);
	printf("running kernel : %u.%u.%u extra=\"%s\" -> code 0x%06x\n", a, b, c,
	       extra, KERNEL_VERSION(a, b, c > 255 ? 255 : c));
	printf("built against  : LINUX_VERSION_CODE 0x%06x = %d.%d.%d\n",
	       LINUX_VERSION_CODE, LINUX_VERSION_CODE >> 16,
	       (LINUX_VERSION_CODE >> 8) & 0xff, LINUX_VERSION_CODE & 0xff);
	printf("glibc          : %s\n", gnu_get_libc_version());
	if (KERNEL_VERSION(a, b, 0) >= KERNEL_VERSION(7, 0, 0))
		printf("this is a 7.x kernel (numbering since 2026-04-12)\n");
	return EXIT_SUCCESS;
}
