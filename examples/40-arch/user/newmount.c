// SPDX-License-Identifier: BSD-3-Clause
/*
 * newmount.c - mount hellofs with the new mount API (5.2+):
 *   fsopen() -> fsconfig() -> fsmount() -> (use the detached mount)
 *   -> move_mount() to attach it at a directory.
 * Also shows the error log that the kernel writes into the fs_context fd.
 * usage: newmount MOUNTPOINT
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <unistd.h>

/* Messages logged by the kernel (errorfc/invalfc) are read from the fd. */
static void dump_log(int fsfd)
{
	char msg[256];
	ssize_t n;

	while ((n = read(fsfd, msg, sizeof(msg) - 1)) > 0) {
		msg[n] = 0;
		msg[strcspn(msg, "\n")] = 0;
		printf("  kernel log: \"%s\"\n", msg);
	}
}

int main(int argc, char **argv)
{
	char buf[128];
	int fsfd, mfd, fd;
	ssize_t n;

	if (argc != 2) {
		fprintf(stderr, "usage: %s MOUNTPOINT\n", argv[0]);
		return 1;
	}
	fsfd = fsopen("hellofs", FSOPEN_CLOEXEC);
	if (fsfd < 0) {
		perror("fsopen");
		return 1;
	}
	printf("fsopen(\"hellofs\") = %d\n", fsfd);

	/* A bad option first: the error text comes back through fsfd */
	if (fsconfig(fsfd, FSCONFIG_SET_STRING, "colour", "blue", 0) < 0)
		printf("fsconfig(colour=blue) = -1 %s\n", strerrorname_np(errno));
	dump_log(fsfd);

	if (fsconfig(fsfd, FSCONFIG_SET_STRING, "greeting", "Salut", 0) < 0 ||
	    fsconfig(fsfd, FSCONFIG_CMD_CREATE, NULL, NULL, 0) < 0) {
		perror("fsconfig");
		dump_log(fsfd);
		return 1;
	}
	printf("fsconfig(greeting=Salut), fsconfig(CMD_CREATE): ok\n");

	mfd = fsmount(fsfd, FSMOUNT_CLOEXEC, MOUNT_ATTR_NODEV | MOUNT_ATTR_NOEXEC);
	if (mfd < 0) {
		perror("fsmount");
		return 1;
	}
	printf("fsmount() = %d (detached mount, not in any namespace yet)\n", mfd);

	/* The detached mount is usable through its fd, like a directory fd */
	fd = openat(mfd, "hello", O_RDONLY);
	n = fd >= 0 ? read(fd, buf, sizeof(buf) - 1) : -1;
	if (n > 0) {
		buf[n] = 0;
		printf("openat(mfd, \"hello\"): %s", buf);
	}
	if (fd >= 0)
		close(fd);

	if (move_mount(mfd, "", AT_FDCWD, argv[1], MOVE_MOUNT_F_EMPTY_PATH) < 0) {
		perror("move_mount");
		return 1;
	}
	printf("move_mount() -> attached on %s\n", argv[1]);
	close(mfd);
	close(fsfd);
	return 0;
}
