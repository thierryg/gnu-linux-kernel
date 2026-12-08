// SPDX-License-Identifier: BSD-3-Clause
/*
 * unix_fdpass.c - pass an open file descriptor to another process over an
 * AF_UNIX socket (SCM_RIGHTS ancillary data), and read the peer's
 * credentials (SO_PEERCRED). The child reads a file it never opened.
 *   unix_fdpass FILE
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/wait.h>

static int send_fd(int sock, int fd)
{
	char dummy = 'F';
	struct iovec iov = { .iov_base = &dummy, .iov_len = 1 };
	union {				/* aligned buffer for one cmsg */
		char buf[CMSG_SPACE(sizeof(int))];
		struct cmsghdr align;
	} u;
	struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1,
			      .msg_control = u.buf,
			      .msg_controllen = sizeof(u.buf) };
	struct cmsghdr *c = CMSG_FIRSTHDR(&msg);

	c->cmsg_level = SOL_SOCKET;
	c->cmsg_type = SCM_RIGHTS;
	c->cmsg_len = CMSG_LEN(sizeof(int));
	memcpy(CMSG_DATA(c), &fd, sizeof(int));
	return sendmsg(sock, &msg, 0);
}

static int recv_fd(int sock)
{
	char dummy;
	struct iovec iov = { .iov_base = &dummy, .iov_len = 1 };
	union {
		char buf[CMSG_SPACE(sizeof(int))];
		struct cmsghdr align;
	} u;
	struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1,
			      .msg_control = u.buf,
			      .msg_controllen = sizeof(u.buf) };
	struct cmsghdr *c;
	int fd = -1;

	/* MSG_CMSG_CLOEXEC: the received descriptor gets O_CLOEXEC */
	if (recvmsg(sock, &msg, MSG_CMSG_CLOEXEC) <= 0)
		return -1;
	for (c = CMSG_FIRSTHDR(&msg); c; c = CMSG_NXTHDR(&msg, c))
		if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS)
			memcpy(&fd, CMSG_DATA(c), sizeof(int));
	return fd;
}

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "/etc/hostname";
	int sv[2];
	pid_t pid;

	if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) < 0) {
		perror("socketpair");
		return 1;
	}
	pid = fork();
	if (pid == 0) {			/* child: receiver */
		struct ucred cred;
		socklen_t len = sizeof(cred);
		char buf[256];
		ssize_t n;
		int fd;

		close(sv[0]);
		getsockopt(sv[1], SOL_SOCKET, SO_PEERCRED, &cred, &len);
		printf("child  %d: peer is pid %d uid %d gid %d\n",
		       getpid(), cred.pid, cred.uid, cred.gid);
		fd = recv_fd(sv[1]);
		n = read(fd, buf, sizeof(buf) - 1);
		buf[n > 0 ? n : 0] = '\0';
		printf("child  %d: received fd %d, read %zd bytes: %s",
		       getpid(), fd, n, buf);
		if (n > 0 && buf[n - 1] != '\n')
			putchar('\n');
		return 0;
	}
	close(sv[1]);
	{
		int fd = open(path, O_RDONLY | O_CLOEXEC);

		if (fd < 0) {
			perror(path);
			return 1;
		}
		printf("parent %d: opened %s as fd %d, sending it\n",
		       getpid(), path, fd);
		fflush(stdout);
		send_fd(sv[0], fd);
		close(fd);	/* the child's copy keeps the file open */
	}
	waitpid(pid, NULL, 0);
	return 0;
}
