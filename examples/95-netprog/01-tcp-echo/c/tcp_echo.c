// SPDX-License-Identifier: BSD-3-Clause
/*
 * tcp_echo.c - blocking TCP echo server and client, IPv6 dual-stack.
 *   tcp_echo server PORT [MAXCONN]   serve until SIGTERM/SIGINT (or MAXCONN clients)
 *   tcp_echo client HOST PORT MESSAGE
 * The server listens on [::]:PORT with IPV6_V6ONLY=0, so IPv4 clients show up
 * as IPv4-mapped addresses (::ffff:a.b.c.d). The client resolves HOST with
 * getaddrinfo(), tries every address, half-closes after sending (SHUT_WR) and
 * reads the echo until EOF.
 */
#define _GNU_SOURCE
#include <netdb.h>
#include <signal.h>
#include "../../common/netutil.h"

static volatile sig_atomic_t stop;

static void on_signal(int sig)
{
	(void)sig;
	stop = 1;
}

static int server(const char *port, long maxconn)
{
	struct sockaddr_in6 a = { .sin6_family = AF_INET6,
				  .sin6_addr = IN6ADDR_ANY_INIT };
	struct sigaction sa = { .sa_handler = on_signal };	/* no SA_RESTART */
	int one = 1, zero = 0, fd;
	long served = 0;

	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	a.sin6_port = htons((uint16_t)atoi(port));
	fd = socket(AF_INET6, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		die("socket");
	/* restart without waiting for TIME_WAIT sockets of a previous run */
	if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one)))
		die("SO_REUSEADDR");
	/* dual stack: accept IPv4 too (the default comes from net.ipv6.bindv6only) */
	if (setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &zero, sizeof(zero)))
		die("IPV6_V6ONLY");
	if (bind(fd, (struct sockaddr *)&a, sizeof(a)))
		die("bind");
	if (listen(fd, SOMAXCONN))
		die("listen");
	printf("c server: listening on [::]:%s\n", port);
	fflush(stdout);

	while (!stop && (maxconn == 0 || served < maxconn)) {
		struct sockaddr_storage peer;
		socklen_t plen = sizeof(peer);
		char buf[4096], name[SA_STRLEN];
		ssize_t n;
		int c = accept4(fd, (struct sockaddr *)&peer, &plen, SOCK_CLOEXEC);

		if (c < 0) {
			if (errno == EINTR)	/* a signal arrived: re-check stop */
				continue;
			die("accept4");
		}
		sa_str((struct sockaddr *)&peer, name, sizeof(name));
		printf("c server: connection from %s%s\n", name,
		       IN6_IS_ADDR_V4MAPPED(&((struct sockaddr_in6 *)&peer)->sin6_addr)
		       ? " (IPv4-mapped)" : "");
		while ((n = read(c, buf, sizeof(buf))) != 0) {
			if (n < 0) {
				if (errno == EINTR)
					continue;
				perror("read");
				break;
			}
			if (write_all(c, buf, (size_t)n)) {
				perror("write");
				break;
			}
		}
		close(c);	/* EOF from the client: close our side too */
		served++;
	}
	printf("c server: %s after %ld connection(s)\n",
	       stop ? "signal received, exiting" : "done", served);
	close(fd);
	return 0;
}

static int client(const char *host, const char *port, const char *msg)
{
	struct addrinfo hints = { .ai_family = AF_UNSPEC, .ai_socktype = SOCK_STREAM };
	struct addrinfo *res, *ai;
	char buf[4096], l[SA_STRLEN], r[SA_STRLEN];
	struct sockaddr_storage local;
	socklen_t llen = sizeof(local);
	ssize_t n, total = 0;
	int fd = -1, err;

	err = getaddrinfo(host, port, &hints, &res);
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
		fprintf(stderr, "connect %s: %s\n",
			sa_str(ai->ai_addr, r, sizeof(r)), strerror(errno));
		close(fd);
		fd = -1;
	}
	if (fd < 0) {
		freeaddrinfo(res);
		return 1;
	}
	getsockname(fd, (struct sockaddr *)&local, &llen);
	printf("c client: %s -> %s\n", sa_str((struct sockaddr *)&local, l, sizeof(l)),
	       sa_str(ai->ai_addr, r, sizeof(r)));
	freeaddrinfo(res);
	if (write_all(fd, msg, strlen(msg)))
		die("write");
	shutdown(fd, SHUT_WR);	/* half-close: the server sees EOF */
	while ((n = read(fd, buf + total, sizeof(buf) - 1 - (size_t)total)) > 0)
		total += n;	/* the echo may arrive in several pieces */
	if (n < 0)
		die("read");
	buf[total] = '\0';
	printf("c client: echo \"%s\" (%zd bytes)\n", buf, total);
	close(fd);
	return 0;
}

int main(int argc, char **argv)
{
	if (argc >= 3 && !strcmp(argv[1], "server"))
		return server(argv[2], argc > 3 ? atol(argv[3]) : 0);
	if (argc == 5 && !strcmp(argv[1], "client"))
		return client(argv[2], argv[3], argv[4]);
	fprintf(stderr, "usage: %s server PORT [MAXCONN] | client HOST PORT MSG\n",
		argv[0]);
	return 2;
}
