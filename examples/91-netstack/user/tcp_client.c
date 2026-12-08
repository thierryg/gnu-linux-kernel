// SPDX-License-Identifier: BSD-3-Clause
/*
 * tcp_client.c - resolve HOST with getaddrinfo(), connect(), send MESSAGE,
 * read the echo, optionally keep the connection open SECONDS (for ss).
 *   tcp_client HOST PORT MESSAGE [SECONDS]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <netdb.h>
#include <sys/socket.h>

int main(int argc, char **argv)
{
	struct addrinfo hints = { .ai_socktype = SOCK_STREAM }, *res, *ai;
	char buf[4096];
	ssize_t n;
	int fd = -1, err;

	if (argc < 4) {
		fprintf(stderr, "usage: %s HOST PORT MESSAGE [SECONDS]\n", argv[0]);
		return 2;
	}
	err = getaddrinfo(argv[1], argv[2], &hints, &res);
	if (err) {
		fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(err));
		return 1;
	}
	for (ai = res; ai; ai = ai->ai_next) {	/* try each address in turn */
		fd = socket(ai->ai_family, ai->ai_socktype | SOCK_CLOEXEC,
			    ai->ai_protocol);
		if (fd < 0)
			continue;
		if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0)
			break;
		close(fd);
		fd = -1;
	}
	freeaddrinfo(res);
	if (fd < 0) {
		perror("connect");
		return 1;
	}
	send(fd, argv[3], strlen(argv[3]), 0);
	n = recv(fd, buf, sizeof(buf) - 1, 0);
	if (n < 0)
		n = 0;
	buf[n] = '\0';
	printf("client: sent \"%s\", received \"%s\"\n", argv[3], buf);
	fflush(stdout);
	if (argc > 4)
		sleep(atoi(argv[4]));
	shutdown(fd, SHUT_WR);	/* send FIN, then close */
	close(fd);
	return 0;
}
