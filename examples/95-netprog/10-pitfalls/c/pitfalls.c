// SPDX-License-Identifier: BSD-3-Clause
/*
 * pitfalls.c - the classic socket programming traps, each one reproduced.
 *   pitfalls partial              short writes on a non-blocking socket
 *   pitfalls closer PORT N        accept N connections and close them at once
 *   pitfalls sigpipe HOST PORT [nosignal]   write twice to a closed peer
 *   pitfalls eintr restart|norestart|timeout   a signal during a blocking recv()
 *   pitfalls timewait PORT        active close, then bind() again (uses PORT, PORT+1)
 *   pitfalls nagle-server PORT    read 20-byte requests, answer 1 byte
 *   pitfalls nagle HOST PORT nagle|nodelay|writev   write-write-read latency
 *   pitfalls backlog PORT N       listen(fd, N), never accept, count connects
 *   pitfalls fdlimit              RLIMIT_NOFILE and EMFILE
 *   pitfalls byteorder            htons() and what happens without it
 *   pitfalls v6only PORT          IPV6_V6ONLY=1 vs IPv4 clients
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <time.h>
#include "../../common/netutil.h"

static double now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static int tcp_listen(int port, int reuse, int backlog)
{
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port) };
	int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);

	if (reuse)
		setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
	if (bind(fd, (struct sockaddr *)&a, sizeof(a)) || listen(fd, backlog))
		return -1;
	return fd;
}

static int tcp_connect(const char *host, int port)
{
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port) };
	int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);

	inet_pton(AF_INET, host, &a.sin_addr);
	if (connect(fd, (struct sockaddr *)&a, sizeof(a)))
		die("connect");
	return fd;
}

/* 1. a write() may accept fewer bytes than asked: always loop */
static int partial(void)
{
	static char big[8 << 20];
	int ls = tcp_listen(0, 0, 1), c, s;
	struct sockaddr_in a;
	socklen_t len = sizeof(a);
	ssize_t n;

	getsockname(ls, (struct sockaddr *)&a, &len);	/* port 0: kernel's choice */
	c = tcp_connect("127.0.0.1", ntohs(a.sin_port));
	s = accept(ls, NULL, NULL);	/* nobody reads on s */
	fcntl(c, F_SETFL, O_NONBLOCK);
	n = send(c, big, sizeof(big), 0);
	printf("non-blocking send(8 MiB) returned %zd: a short write\n", n);
	n = send(c, big, sizeof(big), 0);
	printf("second send() returned %zd (%s)\n", n, n < 0 ? strerror(errno) : "");
	close(s);
	close(c);
	close(ls);
	return 0;
}

static int closer(int port, int n)
{
	int ls = tcp_listen(port, 1, 16);

	if (ls < 0)
		die("listen");
	printf("closer: port %d\n", port);
	fflush(stdout);
	while (n--)
		close(accept(ls, NULL, NULL));
	return 0;
}

/* 2. writing to a connection the peer has closed */
static int sigpipe(const char *host, int port, int nosignal)
{
	int fd = tcp_connect(host, port);
	ssize_t n;

	usleep(100000);	/* the peer has closed by now */
	n = send(fd, "x", 1, nosignal ? MSG_NOSIGNAL : 0);
	printf("c: first write: %zd (accepted locally; the peer answers RST)\n", n);
	fflush(stdout);
	usleep(100000);
	n = send(fd, "x", 1, nosignal ? MSG_NOSIGNAL : 0);	/* SIGPIPE here */
	printf("c: second write: %zd (%s)\n", n, n < 0 ? strerror(errno) : "");
	return 0;
}

/* 3. EINTR: a signal interrupts a blocking call */
static volatile sig_atomic_t got;

static void on_alarm(int sig)
{
	(void)sig;
	got++;
}

static int eintr(const char *mode)
{
	struct sigaction sa = { .sa_handler = on_alarm };
	int sv[2];
	char buf[64];
	ssize_t n;
	double t0;

	if (!strcmp(mode, "restart") || !strcmp(mode, "timeout"))
		sa.sa_flags = SA_RESTART;
	sigaction(SIGALRM, &sa, NULL);
	socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
	if (!strcmp(mode, "timeout")) {
		struct timeval tv = { .tv_sec = 5 };

		setsockopt(sv[0], SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	}
	if (fork() == 0) {	/* the data arrives after 2 s */
		sleep(2);
		if (write(sv[1], "late data", 9) < 0)
			_exit(1);
		_exit(0);
	}
	alarm(1);	/* the signal arrives after 1 s */
	t0 = now();
	n = recv(sv[0], buf, sizeof(buf), 0);
	printf("%-9s: recv() = %zd after %.1f s (%s), signals caught: %d\n", mode, n,
	       now() - t0, n < 0 ? strerror(errno) : "data", (int)got);
	wait(NULL);
	return 0;
}

/* 4. TIME_WAIT is left on the side that closes first. The TIME_WAIT socket
 * keeps the SO_REUSEADDR flag of the socket it comes from (the accepted one,
 * which inherits it from the listener): both must have it for bind() to pass. */
static int timewait(int port)
{
	for (int first = 0; first <= 1; first++, port++) {
		int ls = tcp_listen(port, first, 1), c, s;

		if (ls < 0)
			die("listen");
		c = tcp_connect("127.0.0.1", port);
		s = accept(ls, NULL, NULL);
		close(s);	/* the server closes first: its side goes to TIME_WAIT */
		usleep(50000);
		close(c);
		close(ls);
		usleep(50000);
		printf("port %d, first listener %s SO_REUSEADDR, server closed first:\n",
		       port, first ? "with" : "without");
		for (int again = 0; again <= 1; again++) {
			ls = tcp_listen(port, again, 1);
			printf("  restart %s SO_REUSEADDR: %s\n",
			       again ? "with   " : "without",
			       ls < 0 ? strerror(errno) : "ok");
			if (ls >= 0)
				close(ls);
		}
	}
	return 0;
}

/* 5. Nagle + delayed ACK: the write-write-read pattern */
static int nagle_server(int port)
{
	int ls = tcp_listen(port, 1, 16);
	char buf[20];

	if (ls < 0)
		die("listen");
	printf("nagle-server: port %d\n", port);
	fflush(stdout);
	for (;;) {
		int c = accept(ls, NULL, NULL);

		for (;;) {
			size_t got = 0;

			while (got < sizeof(buf)) {
				ssize_t r = read(c, buf + got, sizeof(buf) - got);

				if (r <= 0)
					goto next;
				got += (size_t)r;
			}
			if (write(c, "k", 1) != 1)
				break;
		}
next:
		close(c);
	}
	return 0;
}

static int nagle(const char *host, int port, const char *mode)
{
	int fd = tcp_connect(host, port), one = 1, i, iters = 20;
	char hdr[10] = "HEADER....", body[10] = "BODY......", r;
	double t0 = now();

	if (!strcmp(mode, "nodelay"))
		setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
	for (i = 0; i < iters; i++) {
		if (!strcmp(mode, "writev")) {	/* the real fix: one write */
			struct iovec iov[2] = { { hdr, 10 }, { body, 10 } };

			if (writev(fd, iov, 2) != 20)
				die("writev");
		} else {
			if (write(fd, hdr, 10) != 10 || write(fd, body, 10) != 10)
				die("write");
		}
		if (read(fd, &r, 1) != 1)
			die("read");
	}
	printf("%-8s: %d requests, %.2f ms per request\n", mode, iters,
	       (now() - t0) * 1e3 / iters);
	close(fd);
	return 0;
}

/* 6. the backlog bounds the accept queue (capped by net.core.somaxconn) */
static int backlog(int port, int n)
{
	int ls = tcp_listen(port, 1, n), ok = 0, i;
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port),
				 .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
	struct pollfd p[10];
	char cmd[64];

	if (ls < 0)
		die("listen");
	for (i = 0; i < 10; i++) {
		p[i].fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
		p[i].events = POLLOUT;
		connect(p[i].fd, (struct sockaddr *)&a, sizeof(a));	/* EINPROGRESS */
	}
	poll(p, 10, 1500);
	for (i = 0; i < 10; i++) {
		int err = 0;
		socklen_t l = sizeof(err);

		getsockopt(p[i].fd, SOL_SOCKET, SO_ERROR, &err, &l);
		if ((p[i].revents & POLLOUT) && !err)
			ok++;
	}
	printf("listen(fd, %d), no accept(): %d of 10 connects completed in 1.5 s\n", n,
	       ok);
	fflush(stdout);
	snprintf(cmd, sizeof(cmd), "ss -ltn 'sport = :%d'", port);
	if (system(cmd) < 0)
		perror("system");
	return 0;
}

/* 7. every socket is a file descriptor: RLIMIT_NOFILE applies */
static int fdlimit(void)
{
	struct rlimit rl = { 16, 16 };
	int n = 0;

	setrlimit(RLIMIT_NOFILE, &rl);
	while (socket(AF_INET, SOCK_STREAM, 0) >= 0)
		n++;
	printf("RLIMIT_NOFILE=16: %d sockets created, then: %s\n", n, strerror(errno));
	return 0;
}

/* 8. network byte order */
static int byteorder(void)
{
	uint16_t port = 8080, net = htons(port);
	unsigned char *b = (unsigned char *)&net;
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = 8080 };	/* BUG */
	socklen_t len = sizeof(a);
	int fd = socket(AF_INET, SOCK_STREAM, 0);

	printf("host order 8080 = 0x%04x; htons(8080) = 0x%04x, "
	       "bytes in memory %02x %02x\n",
	       port, net, b[0], b[1]);
	bind(fd, (struct sockaddr *)&a, sizeof(a));
	getsockname(fd, (struct sockaddr *)&a, &len);
	printf("sin_port = 8080 without htons(): bound to port %u\n", ntohs(a.sin_port));
	printf("inet_addr(\"10.0.0.1\") = 0x%08x, ntohl() = 0x%08x\n",
	       inet_addr("10.0.0.1"), ntohl(inet_addr("10.0.0.1")));
	return 0;
}

/* 9. IPV6_V6ONLY decides whether [::] also receives IPv4 */
static int v6only(int port)
{
	for (int only = 0; only <= 1; only++) {
		struct sockaddr_in6 a6 = { .sin6_family = AF_INET6,
					   .sin6_port = htons(port),
					   .sin6_addr = IN6ADDR_ANY_INIT };
		struct sockaddr_in a4 = { .sin_family = AF_INET, .sin_port = htons(port),
					  .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
		int one = 1, ls = socket(AF_INET6, SOCK_STREAM, 0);
		int c = socket(AF_INET, SOCK_STREAM, 0);

		setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
		setsockopt(ls, IPPROTO_IPV6, IPV6_V6ONLY, &only, sizeof(only));
		if (bind(ls, (struct sockaddr *)&a6, sizeof(a6)) || listen(ls, 4))
			die("bind");
		printf("[::]:%d IPV6_V6ONLY=%d, IPv4 client: %s\n", port, only,
		       connect(c, (struct sockaddr *)&a4, sizeof(a4)) ? strerror(errno) :
		       "connected");
		close(c);
		close(ls);
	}
	return 0;
}

int main(int argc, char **argv)
{
	const char *c = argc > 1 ? argv[1] : "";

	if (!strcmp(c, "partial"))
		return partial();
	if (!strcmp(c, "closer") && argc == 4)
		return closer(atoi(argv[2]), atoi(argv[3]));
	if (!strcmp(c, "sigpipe") && argc >= 4)
		return sigpipe(argv[2], atoi(argv[3]), argc == 5);
	if (!strcmp(c, "eintr") && argc == 3)
		return eintr(argv[2]);
	if (!strcmp(c, "timewait") && argc == 3)
		return timewait(atoi(argv[2]));
	if (!strcmp(c, "nagle-server") && argc == 3)
		return nagle_server(atoi(argv[2]));
	if (!strcmp(c, "nagle") && argc == 5)
		return nagle(argv[2], atoi(argv[3]), argv[4]);
	if (!strcmp(c, "backlog") && argc == 4)
		return backlog(atoi(argv[2]), atoi(argv[3]));
	if (!strcmp(c, "fdlimit"))
		return fdlimit();
	if (!strcmp(c, "byteorder"))
		return byteorder();
	if (!strcmp(c, "v6only") && argc == 3)
		return v6only(atoi(argv[2]));
	fprintf(stderr, "usage: see the comment at the top of pitfalls.c\n");
	return 2;
}
