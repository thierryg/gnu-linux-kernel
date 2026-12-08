// SPDX-License-Identifier: BSD-3-Clause
/*
 * tcp_echo_epoll.c - a dual-stack, non-blocking TCP echo server driven by
 * epoll(7): socket(AF_INET6) with IPV6_V6ONLY=0 also accepts IPv4 clients
 * (seen as ::ffff:a.b.c.d). Exits after serving MAXCLIENTS connections.
 *   tcp_echo_epoll PORT MAXCLIENTS
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/epoll.h>
#include <sys/socket.h>

#define MAXEV 16

static void die(const char *what)
{
	perror(what);
	exit(1);
}

int main(int argc, char **argv)
{
	int port = argc > 1 ? atoi(argv[1]) : 7000;
	int maxclients = argc > 2 ? atoi(argv[2]) : 1;
	struct sockaddr_in6 sa = { .sin6_family = AF_INET6,
				   .sin6_addr = IN6ADDR_ANY_INIT };
	struct epoll_event ev, evs[MAXEV];
	int lfd, ep, one = 1, zero = 0, served = 0;

	lfd = socket(AF_INET6, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
	if (lfd < 0)
		die("socket");
	setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	setsockopt(lfd, IPPROTO_IPV6, IPV6_V6ONLY, &zero, sizeof(zero));
	sa.sin6_port = htons(port);
	if (bind(lfd, (struct sockaddr *)&sa, sizeof(sa)) < 0)
		die("bind");
	if (listen(lfd, SOMAXCONN) < 0)	/* capped by net.core.somaxconn */
		die("listen");

	ep = epoll_create1(EPOLL_CLOEXEC);
	ev.events = EPOLLIN;
	ev.data.fd = lfd;
	epoll_ctl(ep, EPOLL_CTL_ADD, lfd, &ev);
	printf("server: listening on [::]:%d (dual stack)\n", port);
	fflush(stdout);

	while (served < maxclients) {
		int i, n = epoll_wait(ep, evs, MAXEV, 10000);

		if (n == 0) {
			printf("server: timeout\n");
			break;
		}
		for (i = 0; i < n; i++) {
			int fd = evs[i].data.fd;

			if (fd == lfd) {
				struct sockaddr_in6 peer;
				socklen_t len = sizeof(peer);
				char ip[INET6_ADDRSTRLEN];
				int cfd = accept4(lfd, (struct sockaddr *)&peer, &len,
						  SOCK_NONBLOCK | SOCK_CLOEXEC);

				if (cfd < 0)
					continue;
				inet_ntop(AF_INET6, &peer.sin6_addr, ip, sizeof(ip));
				printf("server: accept4() -> fd %d from [%s]:%u\n",
				       cfd, ip, ntohs(peer.sin6_port));
				ev.events = EPOLLIN | EPOLLRDHUP;
				ev.data.fd = cfd;
				epoll_ctl(ep, EPOLL_CTL_ADD, cfd, &ev);
			} else {
				char buf[4096];
				ssize_t r = recv(fd, buf, sizeof(buf), 0);

				if (r > 0) {
					printf("server: fd %d echoes %zd bytes\n", fd, r);
					send(fd, buf, r, MSG_NOSIGNAL);
				} else if (r == 0 || (errno != EAGAIN && errno != EINTR)) {
					printf("server: fd %d closed by peer\n", fd);
					epoll_ctl(ep, EPOLL_CTL_DEL, fd, NULL);
					close(fd);
					served++;
				}
			}
			fflush(stdout);
		}
	}
	close(ep);
	close(lfd);
	return 0;
}
