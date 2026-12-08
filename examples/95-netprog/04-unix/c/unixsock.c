// SPDX-License-Identifier: BSD-3-Clause
/*
 * unixsock.c - AF_UNIX sockets: credentials, descriptor passing, datagrams.
 *   unixsock server PATH FILE   accept one client, print its SO_PEERCRED,
 *                               open FILE and send the descriptor (SCM_RIGHTS)
 *   unixsock client PATH        receive a descriptor and read the file with it
 *   unixsock dgram PATH         SOCK_DGRAM: message boundaries are preserved
 * A PATH starting with '@' is in the abstract namespace (no file is created;
 * the name lives in the network namespace and disappears with the socket).
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stddef.h>
#include "../../common/netutil.h"

/* fill a sockaddr_un; return the address length to pass to bind/connect */
static socklen_t unix_addr(struct sockaddr_un *a, const char *path)
{
	size_t n = strlen(path);

	memset(a, 0, sizeof(*a));
	a->sun_family = AF_UNIX;
	if (n >= sizeof(a->sun_path)) {
		fprintf(stderr, "path too long\n");
		exit(2);
	}
	memcpy(a->sun_path, path, n);
	if (path[0] == '@')	/* abstract: leading NUL, length counts exactly */
		a->sun_path[0] = '\0';
	return (socklen_t)(offsetof(struct sockaddr_un, sun_path) + n +
			   (path[0] == '@' ? 0 : 1));
}

static int server(const char *path, const char *file)
{
	struct sockaddr_un a;
	socklen_t alen = unix_addr(&a, path);
	struct ucred cred;
	socklen_t clen = sizeof(cred);
	int ls, c, fd;
	char byte = 'F';
	union {		/* correctly aligned room for one SCM_RIGHTS message */
		struct cmsghdr h;
		char buf[CMSG_SPACE(sizeof(int))];
	} ctl;
	struct iovec iov = { &byte, 1 };	/* at least one byte of real data */
	struct msghdr m = { .msg_iov = &iov, .msg_iovlen = 1,
			    .msg_control = ctl.buf, .msg_controllen = sizeof(ctl.buf) };
	struct cmsghdr *cm;

	if (path[0] != '@')
		unlink(path);	/* a stale socket file makes bind() fail: EADDRINUSE */
	ls = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (ls < 0 || bind(ls, (struct sockaddr *)&a, alen) || listen(ls, 8))
		die("socket/bind/listen");
	printf("c server: listening on %s\n", path);
	fflush(stdout);
	c = accept4(ls, NULL, NULL, SOCK_CLOEXEC);
	if (c < 0)
		die("accept4");
	/* credentials of the peer, recorded by the kernel at connect() time */
	if (getsockopt(c, SOL_SOCKET, SO_PEERCRED, &cred, &clen))
		die("SO_PEERCRED");
	printf("c server: peer pid=%d uid=%u gid=%u\n", cred.pid, cred.uid, cred.gid);
	fd = open(file, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		die("open");
	cm = CMSG_FIRSTHDR(&m);
	cm->cmsg_level = SOL_SOCKET;
	cm->cmsg_type = SCM_RIGHTS;
	cm->cmsg_len = CMSG_LEN(sizeof(int));
	memcpy(CMSG_DATA(cm), &fd, sizeof(int));
	if (sendmsg(c, &m, 0) < 0)
		die("sendmsg");
	printf("c server: sent fd %d (%s)\n", fd, file);
	close(fd);	/* the receiver holds its own reference to the open file */
	close(c);
	close(ls);
	if (path[0] != '@')
		unlink(path);
	return 0;
}

static int client(const char *path)
{
	struct sockaddr_un a;
	socklen_t alen = unix_addr(&a, path);
	char byte, data[256];
	union {
		struct cmsghdr h;
		char buf[CMSG_SPACE(sizeof(int))];
	} ctl;
	struct iovec iov = { &byte, 1 };
	struct msghdr m = { .msg_iov = &iov, .msg_iovlen = 1,
			    .msg_control = ctl.buf, .msg_controllen = sizeof(ctl.buf) };
	struct cmsghdr *cm;
	ssize_t n;
	int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0), fd = -1;

	if (s < 0 || connect(s, (struct sockaddr *)&a, alen))
		die("socket/connect");
	/* MSG_CMSG_CLOEXEC: the received descriptor gets FD_CLOEXEC atomically */
	n = recvmsg(s, &m, MSG_CMSG_CLOEXEC);
	if (n < 0)
		die("recvmsg");
	if (n == 0) {
		fprintf(stderr, "c client: server closed, nothing received\n");
		return 1;
	}
	for (cm = CMSG_FIRSTHDR(&m); cm; cm = CMSG_NXTHDR(&m, cm))
		if (cm->cmsg_level == SOL_SOCKET && cm->cmsg_type == SCM_RIGHTS)
			memcpy(&fd, CMSG_DATA(cm), sizeof(int));
	if (fd < 0) {
		fprintf(stderr, "no descriptor received (flags 0x%x)\n", m.msg_flags);
		return 1;
	}
	n = read(fd, data, sizeof(data) - 1);
	if (n < 0)
		die("read");
	data[n] = '\0';
	printf("c client: uid %u got fd %d, read: %s", getuid(), fd, data);
	return 0;
}

static int dgram(const char *path)
{
	struct sockaddr_un a;
	socklen_t alen = unix_addr(&a, path);
	const char *msgs[] = { "one", "a longer second message", "3" };
	char buf[256];
	int r = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	int s = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);

	if (path[0] != '@')
		unlink(path);
	if (r < 0 || s < 0 || bind(r, (struct sockaddr *)&a, alen))
		die("socket/bind");
	for (int i = 0; i < 3; i++)
		if (sendto(s, msgs[i], strlen(msgs[i]), 0,
			   (struct sockaddr *)&a, alen) < 0)
			die("sendto");
	for (int i = 0; i < 3; i++) {	/* one recv() = one whole message */
		ssize_t n = recv(r, buf, sizeof(buf), 0);

		printf("c dgram: message %d: %zd bytes \"%.*s\"\n", i, n, (int)n, buf);
	}
	if (path[0] != '@')
		unlink(path);
	return 0;
}

int main(int argc, char **argv)
{
	if (argc == 4 && !strcmp(argv[1], "server"))
		return server(argv[2], argv[3]);
	if (argc == 3 && !strcmp(argv[1], "client"))
		return client(argv[2]);
	if (argc == 3 && !strcmp(argv[1], "dgram"))
		return dgram(argv[2]);
	fprintf(stderr, "usage: unixsock server PATH FILE | client PATH | dgram PATH\n");
	return 2;
}
