// SPDX-License-Identifier: BSD-3-Clause
/*
 * uring_echo.c - TCP echo server on io_uring (liburing).
 *   uring_echo PORT
 * Instead of "wait for readiness, then call read()" (epoll), we submit the
 * operations themselves to the submission queue (SQ) and reap their results
 * from the completion queue (CQ), both rings shared with the kernel:
 *   - one multishot accept (5.19) produces a CQE per new connection
 *   - per connection: recv, then send of what was received, then recv...
 * io_uring_submit_and_wait() = one io_uring_enter() that submits everything
 * prepared since the last call and waits for at least one completion.
 * Build: gcc uring_echo.c -luring
 */
#define _GNU_SOURCE
#include <liburing.h>
#include <signal.h>
#include "../../common/netutil.h"

#define BUFSZ 65536
#define MAXFD 65536

enum { OP_ACCEPT = 1, OP_RECV, OP_SEND };

struct conn {
	char buf[BUFSZ];
	unsigned int len, off;	/* pending send: buf[off..len) */
};

static struct io_uring ring;
static struct conn *conns[MAXFD];
static volatile sig_atomic_t stop;
static unsigned long n_enter, n_cqe;

/* user_data carries the operation and the descriptor */
static void *tag(int op, int fd)
{
	return (void *)(((uintptr_t)op << 32) | (uint32_t)fd);
}

static struct io_uring_sqe *sqe(void)
{
	struct io_uring_sqe *e = io_uring_get_sqe(&ring);

	if (!e) {	/* SQ full: flush it to the kernel and retry */
		io_uring_submit(&ring);
		e = io_uring_get_sqe(&ring);
	}
	return e;
}

static void post_recv(int fd)
{
	struct io_uring_sqe *e = sqe();

	io_uring_prep_recv(e, fd, conns[fd]->buf, BUFSZ, 0);
	io_uring_sqe_set_data(e, tag(OP_RECV, fd));
}

static void post_send(int fd)
{
	struct conn *c = conns[fd];
	struct io_uring_sqe *e = sqe();

	io_uring_prep_send(e, fd, c->buf + c->off, c->len - c->off, MSG_NOSIGNAL);
	io_uring_sqe_set_data(e, tag(OP_SEND, fd));
}

static void close_conn(int fd)
{
	free(conns[fd]);
	conns[fd] = NULL;
	close(fd);
}

static void on_signal(int sig)
{
	(void)sig;
	stop = 1;
}

int main(int argc, char **argv)
{
	struct sockaddr_in6 a = { .sin6_family = AF_INET6,
				  .sin6_addr = IN6ADDR_ANY_INIT };
	struct sigaction sa = { .sa_handler = on_signal };
	struct io_uring_sqe *e;
	int one = 1, ls, r;

	if (argc != 2) {
		fprintf(stderr, "usage: uring_echo PORT\n");
		return 2;
	}
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	a.sin6_port = htons((uint16_t)atoi(argv[1]));
	ls = socket(AF_INET6, SOCK_STREAM | SOCK_CLOEXEC, 0);
	setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	if (ls < 0 || bind(ls, (struct sockaddr *)&a, sizeof(a)) || listen(ls, SOMAXCONN))
		die("socket/bind/listen");
	/* 256 SQ entries; the CQ is twice as large by default */
	r = io_uring_queue_init(256, &ring, 0);
	if (r < 0) {
		fprintf(stderr, "io_uring_queue_init: %s\n", strerror(-r));
		return 1;
	}
	e = sqe();
	io_uring_prep_multishot_accept(e, ls, NULL, NULL, SOCK_CLOEXEC);
	io_uring_sqe_set_data(e, tag(OP_ACCEPT, ls));
	printf("c io_uring server on port %s\n", argv[1]);
	fflush(stdout);

	while (!stop) {
		struct io_uring_cqe *cqe;
		unsigned int head, seen = 0;

		r = io_uring_submit_and_wait(&ring, 1);
		n_enter++;
		if (r < 0 && r != -EINTR) {
			fprintf(stderr, "io_uring_submit_and_wait: %s\n", strerror(-r));
			break;
		}
		io_uring_for_each_cqe(&ring, head, cqe) {
			uint64_t ud = (uint64_t)(uintptr_t)io_uring_cqe_get_data(cqe);
			int op = (int)(ud >> 32), fd = (int)(uint32_t)ud, res = cqe->res;

			seen++;
			if (op == OP_ACCEPT) {
				if (res >= 0 && res < MAXFD) {
					conns[res] = calloc(1, sizeof(struct conn));
					post_recv(res);
				} else if (res >= 0) {
					close(res);
				}
				/* without F_MORE the multishot accept ended: re-arm it */
				if (!(cqe->flags & IORING_CQE_F_MORE)) {
					e = sqe();
					io_uring_prep_multishot_accept(e, ls, NULL, NULL,
								       SOCK_CLOEXEC);
					io_uring_sqe_set_data(e, tag(OP_ACCEPT, ls));
				}
			} else if (op == OP_RECV) {
				if (res <= 0) {	/* EOF or error */
					close_conn(fd);
					continue;
				}
				conns[fd]->len = (unsigned int)res;
				conns[fd]->off = 0;
				post_send(fd);
			} else if (op == OP_SEND) {
				if (res < 0) {
					close_conn(fd);
					continue;
				}
				conns[fd]->off += (unsigned int)res;
				if (conns[fd]->off < conns[fd]->len)
					post_send(fd);	/* short send: the rest */
				else
					post_recv(fd);
			}
		}
		io_uring_cq_advance(&ring, seen);	/* hand the CQEs back */
		n_cqe += seen;
	}
	printf("stats: io_uring_enter=%lu cqes=%lu (%.1f per enter)\n", n_enter, n_cqe,
	       n_enter ? (double)n_cqe / (double)n_enter : 0.0);
	io_uring_queue_exit(&ring);
	return 0;
}
