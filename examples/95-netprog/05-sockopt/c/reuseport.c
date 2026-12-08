// SPDX-License-Identifier: BSD-3-Clause
/*
 * reuseport.c - spread connections over N worker processes, two ways.
 *   reuseport shared|reuseport|noreuse PORT NPROC NCONN
 *     shared    one listening socket created before fork(), N processes
 *               blocked in accept() on it (the pre-3.9 design: nginx, Apache)
 *     reuseport each worker opens its own socket with SO_REUSEPORT (3.9):
 *               the kernel hashes the 4-tuple to pick one listener
 *     noreuse   same as reuseport without the option: bind() fails
 * The parent then opens NCONN connections to 127.0.0.1:PORT and each worker
 * reports how many it accepted. Workers block in accept() with SO_RCVTIMEO
 * (which also applies to accept) and stop after 1 s without a client.
 */
#define _GNU_SOURCE
#include <sys/time.h>
#include <sys/wait.h>
#include "../../common/netutil.h"

static const char *failed;	/* which call failed in listener() */

static int listener(int port, int reuseport)
{
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port),
				 .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
	struct timeval tv = { .tv_sec = 1 };
	int one = 1, fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);

	if (fd < 0)
		die("socket");
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	/* the workers close first, so the port has TIME_WAIT sockets left from
	 * the previous run: SO_REUSEADDR lets bind() ignore them */
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	if (reuseport && setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof(one)))
		die("SO_REUSEPORT");
	failed = "bind";
	if (bind(fd, (struct sockaddr *)&a, sizeof(a)))
		return -1;
	failed = "listen";	/* two SO_REUSEADDR sockets may bind, not both listen */
	if (listen(fd, 4096))
		return -1;
	return fd;
}

static void worker(int id, int fd, int port, int mode, int report)
{
	int c, n = 0;

	if (fd < 0) {
		fd = listener(port, mode == 1);
		if (fd < 0) {
			printf("worker %d: %s: %s\n", id, failed, strerror(errno));
			fflush(stdout);
			if (write(report, "x", 1) != 1)
				_exit(2);
			_exit(1);
		}
	}
	if (write(report, "r", 1) != 1)	/* tell the parent we are listening */
		_exit(1);
	while ((c = accept(fd, NULL, NULL)) >= 0) {	/* until EAGAIN (timeout) */
		n++;
		close(c);
	}
	printf("worker %d (pid %d): %d connections\n", id, getpid(), n);
	fflush(stdout);
	_exit(0);
}

int main(int argc, char **argv)
{
	struct sockaddr_in a = { .sin_family = AF_INET,
				 .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
	int mode, port, nproc, nconn, shared = -1, pfd[2], i;
	char c;

	if (argc != 5)
		goto usage;
	mode = !strcmp(argv[1], "shared") ? 0 : !strcmp(argv[1], "reuseport") ? 1 :
	       !strcmp(argv[1], "noreuse") ? 2 : -1;
	if (mode < 0)
		goto usage;
	port = atoi(argv[2]);
	nproc = atoi(argv[3]);
	nconn = atoi(argv[4]);
	a.sin_port = htons(port);
	if (mode == 0 && (shared = listener(port, 0)) < 0)
		die("bind");
	if (pipe(pfd))
		die("pipe");
	for (i = 0; i < nproc; i++)
		if (fork() == 0)
			worker(i, shared, port, mode, pfd[1]);
	close(pfd[1]);
	for (i = 0; i < nproc; i++)	/* one byte per worker: listening or failed */
		if (read(pfd[0], &c, 1) != 1)
			break;
	for (i = 0; i < nconn; i++) {
		int s = socket(AF_INET, SOCK_STREAM, 0);

		if (connect(s, (struct sockaddr *)&a, sizeof(a)))
			die("connect");
		close(s);
	}
	while (wait(NULL) > 0)
		;
	return 0;
usage:
	fprintf(stderr, "usage: reuseport shared|reuseport|noreuse PORT NPROC NCONN\n");
	return 2;
}
