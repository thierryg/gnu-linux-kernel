// SPDX-License-Identifier: BSD-3-Clause
/*
 * epoll_echo.c - single-threaded event-driven TCP echo server (epoll).
 *   epoll_echo [-e] [-b BUFSIZE] PORT
 *     -e          edge-triggered (EPOLLET): drain each socket until EAGAIN
 *     (default)   level-triggered: one read per readiness event
 *     -b BUFSIZE  read buffer size (small values show the LT/ET difference)
 * SIGTERM/SIGINT print counters (epoll_wait calls, events, reads, EAGAINs)
 * and exit. Partial writes are kept in a per-connection buffer and flushed on
 * EPOLLOUT; reading from that connection is suspended meanwhile.
 */
#define _GNU_SOURCE
#include <signal.h>
#include <sys/epoll.h>
#include "../../common/netutil.h"

struct conn {
	int fd;
	size_t off, len;	/* pending output: buf[off..len) */
	char buf[];		/* bufsize bytes */
};

static volatile sig_atomic_t stop;
static unsigned long n_wait, n_events, n_reads, n_eagain, n_accepts;
static int et, ep;
static size_t bufsize = 65536;

static void on_signal(int sig)
{
	(void)sig;
	stop = 1;
}

static void set_events(struct conn *c, uint32_t ev, int op)
{
	struct epoll_event e = { .events = ev | (et ? EPOLLET : 0), .data.ptr = c };

	if (epoll_ctl(ep, op, c->fd, &e))
		die("epoll_ctl");
}

static void close_conn(struct conn *c)
{
	close(c->fd);	/* close() also removes it from the epoll set */
	free(c);
}

/* try to send the pending bytes; 1 = all sent, 0 = would block, -1 = error */
static int flush(struct conn *c)
{
	while (c->off < c->len) {
		ssize_t n = send(c->fd, c->buf + c->off, c->len - c->off, MSG_NOSIGNAL);

		if (n < 0)
			return (errno == EAGAIN) ? 0 : -1;
		c->off += (size_t)n;
	}
	c->off = c->len = 0;
	return 1;
}

static void on_readable(struct conn *c)
{
	for (;;) {
		ssize_t n = read(c->fd, c->buf, bufsize);
		int r;

		n_reads++;
		if (n == 0 || (n < 0 && errno != EAGAIN)) {
			close_conn(c);	/* EOF or error */
			return;
		}
		if (n < 0) {	/* EAGAIN: drained (only reached in ET mode) */
			n_eagain++;
			return;
		}
		c->len = (size_t)n;
		r = flush(c);
		if (r < 0) {
			close_conn(c);
			return;
		}
		if (r == 0) {	/* peer is slow: wait for EPOLLOUT, stop reading */
			set_events(c, EPOLLOUT, EPOLL_CTL_MOD);
			return;
		}
		if (!et)	/* LT: one read per event, epoll will tell us again */
			return;
	}
}

static void on_accept(int ls)
{
	for (;;) {	/* the listening socket is always drained */
		int fd = accept4(ls, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
		struct conn *c;

		if (fd < 0) {
			if (errno != EAGAIN && errno != EINTR)
				perror("accept4");
			return;
		}
		n_accepts++;
		c = calloc(1, sizeof(*c) + bufsize);
		if (!c)
			die("calloc");
		c->fd = fd;
		set_events(c, EPOLLIN | EPOLLRDHUP, EPOLL_CTL_ADD);
	}
}

int main(int argc, char **argv)
{
	struct sockaddr_in6 a = { .sin6_family = AF_INET6,
				  .sin6_addr = IN6ADDR_ANY_INIT };
	struct epoll_event e = { .events = EPOLLIN }, evs[64];
	struct sigaction sa = { .sa_handler = on_signal };
	int opt, one = 1, ls;

	while ((opt = getopt(argc, argv, "eb:")) != -1) {
		if (opt == 'e')
			et = 1;
		else if (opt == 'b')
			bufsize = (size_t)atol(optarg);
		else
			goto usage;
	}
	if (optind != argc - 1)
		goto usage;
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	a.sin6_port = htons((uint16_t)atoi(argv[optind]));
	ls = socket(AF_INET6, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
	if (ls < 0)
		die("socket");
	setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	if (bind(ls, (struct sockaddr *)&a, sizeof(a)) || listen(ls, SOMAXCONN))
		die("bind/listen");
	ep = epoll_create1(EPOLL_CLOEXEC);
	if (ep < 0)
		die("epoll_create1");
	e.data.ptr = NULL;	/* NULL marks the listening socket */
	if (epoll_ctl(ep, EPOLL_CTL_ADD, ls, &e))
		die("epoll_ctl");
	printf("c epoll server (%s, %zu-byte reads) on port %s\n",
	       et ? "edge-triggered" : "level-triggered", bufsize, argv[optind]);
	fflush(stdout);

	while (!stop) {
		int i, n = epoll_wait(ep, evs, 64, -1);

		n_wait++;
		if (n < 0) {
			if (errno == EINTR)
				continue;
			die("epoll_wait");
		}
		n_events += (unsigned long)n;
		for (i = 0; i < n; i++) {
			struct conn *c = evs[i].data.ptr;

			if (!c) {
				on_accept(ls);
			} else if (evs[i].events & EPOLLOUT) {
				int r = flush(c);

				if (r < 0)
					close_conn(c);
				else if (r > 0)	/* drained: read again */
					set_events(c, EPOLLIN | EPOLLRDHUP,
						   EPOLL_CTL_MOD);
			} else {
				on_readable(c);
			}
		}
	}
	printf("stats: accepts=%lu epoll_wait=%lu events=%lu reads=%lu eagain=%lu\n",
	       n_accepts, n_wait, n_events, n_reads, n_eagain);
	return 0;
usage:
	fprintf(stderr, "usage: %s [-e] [-b BUFSIZE] PORT\n", argv[0]);
	return 2;
}
